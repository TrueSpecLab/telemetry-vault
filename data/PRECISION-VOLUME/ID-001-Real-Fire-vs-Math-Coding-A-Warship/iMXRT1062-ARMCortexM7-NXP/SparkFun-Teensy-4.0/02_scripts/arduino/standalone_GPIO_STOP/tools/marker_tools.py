#!/usr/bin/env python3
"""Repeated WAIT analyzer. Standard library; 1 kS/s continuous PPK2 CSV.
PASS requires each marker triple, the final live/boot frames and no extra reports.
"""
import argparse,csv,math,statistics,sys
from pathlib import Path
from decode_base import MASK,hash_words,runs,resolve_transition_x,decode
MODES=[(2,10),(10,10),(100,10),(100,1),(10,60)]

def load(path):
    t=[];c=[];d=[]
    with open(path,encoding='utf-8-sig',newline='') as f:
        r=csv.DictReader(f)
        if not r.fieldnames:raise ValueError('empty CSV')
        r.fieldnames=[x.strip() for x in r.fieldnames]
        for row in r:
            ti=float(row['Timestamp(ms)']);v=float(row['Current(uA)'])/1000;s=row['D0-D7'].strip().upper()
            if not math.isfinite(ti) or not math.isfinite(v) or len(s)!=8 or any(x not in '01X-' for x in s):raise ValueError('invalid sample')
            if t and abs(ti-t[-1]-1)>0.01:raise ValueError('expected continuous 1 ms timestamps')
            t.append(ti);c.append(v);d.append(s)
    if len(t)<2:raise ValueError('too few samples')
    return t,c,d

def marker_runs(t,c,d,bit):
    s,_=resolve_transition_x(d,bit); r=runs(t,s,bit)
    # Exclude only a left-censored initial high with current evidence of an unpowered DUT.
    highs=[x for x in r if x[0]=='1']
    if highs:
        q=highs[0]
        if (q[3]==0 and q[4]>=200 and len(highs)>1 and q[2]+500<=highs[1][1]
                and max(c[:100])<1.0 and max(c[:q[4]-150])<1.0
                and statistics.median(c[:q[4]])<0.1):
            print(f'Excluded D{bit} pre-power high {q[1]}–{q[2]} ms');highs=highs[1:]
    return highs,r

def full_report(w,mode,n,event,stage,reset):
    a=w[7]; required=(1<<15)|(1<<18)|(1<<22)|(1<<23)|(1<<29)|(1<<30)
    forbidden=(1<<14)|(1<<16)|(1<<17)|(1<<19)|(1<<20)|(1<<21)|(1<<24)|(1<<25)|(1<<26)
    return (w[1]==0x54536330|mode and w[2]==event and w[3]==w[4]==reset
        and w[5]==(0x63300000|(n<<12)|(mode<<8)|stage) and w[5]^w[6]==MASK and a^w[8]==MASK
        and a&7==6 and (a>>3)&7==5 and a&required==required and not a&forbidden and not w[14]&1
        and (event!=2 or (w[9]==36 and w[10]&3==1 and w[11]&4 and w[14]&2)))

def check(t,c,cc,rr,pp,frames,errors,unknown=False,qualified=False):
    if not frames: print('INCONCLUSIVE: no complete valid report; inspect last marker and current.');return False
    mode=frames[-1][1][1]&15
    if mode>=len(MODES) or any(w[1]!=(0x54536330|mode) for _,w in frames):print('Unexpected/mixed firmware ID');return False
    n,seconds=MODES[mode];good=True
    print(f'Mode {"ABCDE"[mode]}: target {n} x {seconds}s WAIT; observed calls={len(cc)}, WFI={len(rr)}, D5 highs={len(pp)}')
    for start,w in frames:
        stage=w[5];a=w[7];valid=(stage^w[6])==MASK and (a^w[8])==MASK and stage&0xfff00000==0x63300000 and (stage>>8)&15==mode
        print(f'Frame @{start/1000:.3f}s: event={w[2]} reset={w[3]:#x}/{w[4]:#x}, cycle={(stage>>12)&255}, stage={stage:#010x}, journal={valid}, aux={a:#010x}, checksum PASS')
        if a&7 in (4,7) and a^w[8]==MASK:print(f'  RC trim {(a>>3)&255}->{(a>>11)&255}, count {(a>>19)&4095}, retry={a&7==7}')
        if a&7==3 and stage&255==0xE9 and valid:
            labels={3:'DCDC access gate',4:'XTALOSC low-power control (bits 0/4)',5:'Alternate peripheral root',6:'XTAL powered down',7:'DCDC not ready',8:'DCDC auto-switch disabled',9:'DCDC ring powered down',10:'Root/divider baseline mismatch',11:'Pre-peripheral mux mismatch',12:'ARM divider mismatch',13:'ARM PLL mismatch',14:'DCDC voltage target mismatch',15:'Clock handshake busy',16:'CPU frequency bookkeeping mismatch',17:'Bus frequency bookkeeping mismatch',18:'Reset status changed',19:'SLEEPDEEP set',20:'CLPCR LPM violates entry-phase requirement',21:'SysTick control mismatch',22:'CCGR5 mismatch',23:'CCGR6 mismatch',24:'Temperature monitor control mismatch',25:'Temperature panic status set',26:'DCDC required controls differ from baseline'}
            flags=[label for bit,label in labels.items() if a&(1<<bit)]
            print('  v6.3.3a/b E9 diagnostic (immediate re-read): '+('; '.join(flags) if flags else 'no failing predicate on re-read; possible transient'))
            print(f'  CLPCR.LPM={(a>>27)&3}, TEMPSENSE0[1:0]={(a>>29)&3}, calibration retry={bool(a>>31)}')
            if a&(1<<3):print('  DCDC data checks skipped because its access gate was unavailable.')
        if a&7==6:print(f'  phase={(a>>3)&7} DCDC ready={(a>>18)&1} ring powered down={(a>>26)&1} comparator powered down={(a>>27)&1} retry={(a>>28)&1} clock match={(a>>29)&1} tick OK={(a>>30)&1}')
        if (w[3]|w[4])&0x100:print('  Temperature-sensor reset indication; not proof of actual overheating.')
    if errors or unknown:print('Additional frame errors or unresolved digital levels during experiment.');good=False
    if len(frames)!=2:print('Expected exactly one live final report and one final boot report.');good=False
    else:
        reports_ok=full_report(frames[0][1],mode,n,2,0xF3,1) and full_report(frames[1][1],mode,n,1,0xF5,3)
        good=good and reports_ok
        if not reports_ok:print('Final report validation failed.')
    if len(cc)!=n or len(rr)!=n or len(pp)!=n+2:
        print('Marker counts do not match expected cycle count (including live report latch and final heartbeat).');good=False
    durations=[];medians=[];means=[];latencies=[]
    for i,(call,wfi,pulse) in enumerate(zip(cc,rr,pp),1):
        start,end=wfi[1:3];duration=end-start;lat=call[2]-end
        # All markers must nest and be ordered. The WFI interval is slightly shorter than the timer setting.
        valid=(call[1]<=start<end<=call[2]+2 and -2<=lat<=1000 and -2<=pulse[1]-call[2]<=50
            and 470<=pulse[2]-pulse[1]<=550 and abs(duration-seconds*1000)<=max(120,seconds*20))
        if i<len(cc):valid=valid and 450<=cc[i][1]-pulse[2]<=2000
        lo=wfi[3]+150;hi=wfi[4]-10
        vals=c[lo:hi];median=statistics.median(vals) if vals else float('nan');mean=statistics.fmean(vals) if vals else float('nan')
        if not vals or any(all(v>=50 for v in vals[j:j+5]) for j in range(len(vals)-4) if vals[j]>=50):valid=False
        durations.append(duration);latencies.append(lat);medians.append(median);means.append(mean)
        print(f'  cycle {i:3}: WAIT {duration/1000:7.3f}s, restore {lat:6.1f}ms, median {median:8.3f}mA, mean {mean:8.3f}mA, marker checks {"PASS" if valid else "FAIL"}')
        good=good and valid
    if len(pp)==n+2 and len(frames)==2:
        last,latch,final=pp[n-1:n+2];a,b=frames[0][0],frames[1][0]
        good=good and 470<=latch[1]-last[2]<=600 and 300<=a-latch[1]<=450 and 10400<=latch[2]-a<=10800 and 470<=final[1]-latch[2]<=600 and 470<=final[2]-final[1]<=550 and 900<=b-final[2]<=1500
        good=good and t[-1]-b>=13500
    if durations:
        print(f'Observed {len(durations)} paired marker sequences; WAIT median-of-medians {statistics.median(medians):.3f}mA, restoration min/mean/max {min(latencies):.1f}/{statistics.fmean(latencies):.1f}/{max(latencies):.1f} ms')
    print(('QUALIFIED PASS — isolated D0 gaps reconstructed; WAIT, not STOP' if qualified else 'PASS — completed endurance session (WAIT, not STOP)') if good else 'NOT PASS — retain capture; do not advance automatically')
    return bool(good)

def bridge_d0_export_gaps(t,c,d):
    """Opt-in reconstruction, not recovered observations. Only the exact observed
    periodic ---- export pattern, a single missing sample bracketed by the same
    D0 and stable known D4/D5, with compatible current. Never modify D7 or a
    recorded 0/1, or bridge a gap at an observed edge. Raw CSV stays unchanged.
    """
    out=list(d); bridged=[]
    for i in range(1,len(d)-1):
        if not d[i].startswith('----') or t[i]%10000!=9999:continue
        before,after=d[i-1],d[i+1]
        if before[0] not in '01' or before[0]!=after[0]:continue
        if any(d[i][b] not in '01' or not before[b]==d[i][b]==after[b] for b in (4,5)):continue
        if before[0]=='1' and (d[i][4]!='1' or d[i][5]!='0' or max(c[i-1:i+2])>=50):continue
        if max(c[i-1:i+2])-min(c[i-1:i+2])>2:continue
        out[i]=before[0]+d[i][1:];bridged.append(t[i])
    return out,bridged

def analyze(path,allow_isolated_marker_gaps=False):
    t,c,d=load(path);print(f'\n{path}: {len(t)} rows; continuous 1 kS/s')
    missing=sum('-' in s for s in d)
    if missing:print(f'  {missing} rows contain missing digital samples (-); retained as unknown, never interpolated.')
    f,e=decode(t,resolve_transition_x(d)[0]);f2,e2=decode(t,resolve_transition_x(d,toward_next=False)[0])
    if [w for _,w in f]!=[w for _,w in f2]:print('INCONCLUSIVE: D7 edge assignments disagree');return False
    marker_d,bridged=bridge_d0_export_gaps(t,c,d) if allow_isolated_marker_gaps else (d,[])
    if bridged:print(f'  Opt-in reconstruction of {len(bridged)} isolated D0 export gaps; not observed levels: {bridged}')
    cc,cr=marker_runs(t,c,d,4);rr,wr=marker_runs(t,c,marker_d,0);pp,pr=marker_runs(t,c,d,5)
    # X during the actual session is not silently discarded; only isolated edges are resolved.
    unknown=bool(cc and any(x[0] in ('X','-') and x[2]>cc[0][1] and x[1]< (f[-1][0] if f else t[-1]) for r in (cr,wr,pr) for x in r))
    return check(t,c,cc,rr,pp,f,e+e2,unknown,qualified=bool(bridged))

def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('csv',nargs='+',type=Path);p.add_argument('--allow-isolated-marker-gaps',action='store_true',help='Opt in to qualified reconstruction of known periodic isolated D0 export gaps');args=p.parse_args();ok=True
    for path in args.csv:
        try:ok=analyze(path,args.allow_isolated_marker_gaps) and ok
        except (OSError,ValueError,KeyError) as e:print(f'{path}: ERROR {e}');ok=False
    return 0 if ok else 1
if __name__=='__main__':sys.exit(main())
