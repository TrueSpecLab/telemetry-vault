#!/usr/bin/env python3
"""Standalone v6.4.1 (and v6.4.0 marker-compatible) lifecycle validator; no success packet or reset required."""
import argparse,csv,statistics as st,sys
from pathlib import Path
from decode_base import MASK,hash_words,runs,resolve_transition_x
from marker_tools import load,marker_runs,bridge_d0_export_gaps
MAGIC=0x6410D001; LEGACY=0x6410B001; ID=0x54536410
def decode_frames(t,d):
    r=runs(t,d,7); packets=[]; boot=[]; errors=[]
    for i,(level,a,b,_,_) in enumerate(r):
        if level!='1':continue
        ext=275<=b-a<=325; legacy=175<=b-a<=225
        if not(ext or legacy):continue
        if i+1>=len(r):continue
        low=r[i+1]; gap=low[2]-low[1]
        if low[0]!='0' or not ((75<=gap<=110) if ext else (45<=gap<=80)):continue
        try:
            last=None; words=[]; n=5 if ext else 16
            def word(k):
                nonlocal last
                x=0
                for bit in range(32):
                    j=i+2+2*(32*k+bit)
                    if j+1>=len(r):raise ValueError('truncated frame')
                    hi,lo=r[j:j+2]
                    if hi[0]!='1' or lo[0]!='0':raise ValueError('unknown digital level')
                    width=hi[2]-hi[1]
                    if 12<=width<=18:x|=1<<bit
                    elif not 3<=width<=8:raise ValueError(f'pulse width {width}')
                    if last is not None and not 16<=hi[1]-last<=25:raise ValueError('bit spacing')
                    last=hi[1]
                return x
            for k in range(n):words.append(word(k))
            if ext:
                if words[0]!=MAGIC or words[2] not in (1,2,3,4) or words[3]>640:raise ValueError('extended header')
                for k in range(5,6+words[3]):words.append(word(k))
            elif words[0] not in (LEGACY,0x6400B001):raise ValueError('legacy magic')
            if hash_words(words[:-1])!=words[-1]:raise ValueError('checksum')
            if t[-1]<last+20:raise ValueError('truncated last slot')
            (packets if ext else boot).append((a,words))
        except ValueError as e:errors.append(f'{a:.0f} ms: {e}')
    return packets,boot,errors


def check(t,c,d,allow=False,minimum=3):
    good=True
    def require(ok,message):
        nonlocal good
        if not ok:good=False;print('  FAIL:',message)
    marker,gaps=bridge_d0_export_gaps(t,c,d) if allow else (d,[])
    cc,cr=marker_runs(t,c,d,4);rr,wr=marker_runs(t,c,marker,0)
    aa,ar=marker_runs(t,c,d,5);pp,pr=marker_runs(t,c,d,7)
    button=runs(t,resolve_transition_x(d,1)[0],1)
    end=t[-1]+1
    p,b,e=decode_frames(t,resolve_transition_x(d,7)[0]);p2,b2,e2=decode_frames(t,resolve_transition_x(d,7,toward_next=False)[0])
    for a,w in b:print(f'  Fault/config report @{a/1000:.3f}s: ID={w[1]:#010x}, event={w[2]}, reset={w[3]:#x}/{w[4]:#x}, stage={w[5]:#010x}, aux={w[7]:#010x}, journal={w[5]^w[6]==MASK and w[7]^w[8]==MASK}, checksum PASS')
    require(not(p or b or e or p2 or b2 or e2),'unexpected report, reset or corrupt diagnostic frame')
    qualified=bool(gaps) or any(r and r[0][0]=='1' and (not h or r[0]!=h[0]) for h,r in ((cc,cr),(rr,wr),(aa,ar),(pp,pr)))
    print(f'  Markers D4={len(cc)} D0={len(rr)} D5={len(aa)} D7={len(pp)}; D0 reconstructions={len(gaps)}')
    rows=[]
    # Open final sleep is deliberate; do not treat capture-end as a return.
    open_final=bool(cc and rr and cc[-1][2]==end and rr[-1][2]==end)
    n=len(rr)-int(open_final)
    require(open_final,'final sleep not observed through capture end')
    require(n>=minimum,'too few completed GPIO wakes')
    require(len(cc)==len(rr)==n+1 and len(aa)==len(pp)==n+1,'call/WFI/active/proof counts do not match lifecycle (aborted calls require manual review)')
    if not (len(cc)==len(rr)==len(aa)==len(pp)==n+1 and n>=0):return False,rows
    width=pp[0][2]-pp[0][1];gate_mode=1 if 280<=width<=320 else 0 if 380<=width<=420 else None
    require(gate_mode is not None,'missing boot signature (300 ms gated or 400 ms ungated)')
    print('  Boot signature:', 'gated' if gate_mode==1 else 'ungated' if gate_mode==0 else 'unknown')
    require(0<=pp[0][1]-aa[0][1]<=20 and pp[0][2]<=aa[0][2],'boot proof not in initial active window')
    region_start=aa[0][1]
    for r in (cr,wr,ar,pr,button):
        require(not any(q[0] in ('X','-') and q[2]>region_start and q[1]<end for q in r),'unresolved digital samples in lifecycle')
    long_sleep=False;held=False
    def edges(bit_runs,from_ms,to_ms,old,new):
        return [r[1] for prev,r in zip(bit_runs,bit_runs[1:]) if prev[0]==old and r[0]==new and from_ms<=r[1]<=to_ms]
    for i,(call,wfi,active) in enumerate(zip(cc,rr,aa)):
        ca,cz=call[1:3];wa,wz=wfi[1:3];a,z=active[1:3]
        final=i==n
        require(0<=ca-z<=20 and ca<=wa<wz<=cz+2,'active/call/WFI marker nesting')
        require(pp[i][1]>=a and pp[i][2]<=z,'proof outside active interval')
        # Last release while active (or active start when button already high).
        releases=edges(button,a,ca,'0','1')
        lows=[r for r in button if r[0]=='0' and r[2]>a and r[1]<ca]
        last_release=max([a]+releases)
        high_at_call=any(r[0]=='1' and r[1]<=ca<r[2] for r in button)
        idle_ms=ca-last_release
        require(high_at_call and 4900<=idle_ms<=5150,f'cycle {i+1}: five-second HIGH idle interval ({idle_ms} ms)')
        if any(min(r[2],ca)-max(r[1],a)>=2000 for r in lows):held=True
        vals=c[wfi[3]+150:wfi[4]-(0 if final else 10)]
        require(bool(vals),'no stable sleep samples')
        row=dict(cycle=i+1,gate_mode=gate_mode,completed=not final,active_start_ms=a,call_start_ms=ca,wfi_start_ms=wa,wfi_end_or_capture_boundary_ms=wz,observed_sleep_ms=wz-wa,release_to_call_ms=idle_ms,d1_fall_ms=None,button_to_return_ms=None,restore_ms=None,sleep_median_mA=st.median(vals) if vals else None,sleep_mean_mA=st.fmean(vals) if vals else None)
        if final:
            require(wz-wa>=5000,'final sleep observed for less than five seconds')
            require(not edges(button,wa,wz,'1','0'),'unexpected button press in final open sleep')
        else:
            falls=edges(button,wa,wz+5,'1','0')
            match=[x for x in falls if abs(wz-x)<=5]
            require(bool(match) and len(falls)==1,f'cycle {i+1}: missing/ambiguous GPIO edge near WFI return')
            require(0<=cz-wz<=1000 and 0<=aa[i+1][1]-cz<=50,'restoration/active return timing')
            proof=pp[i+1];require(85<=proof[2]-proof[1]<=120 and 0<=proof[1]-aa[i+1][1]<=20,'missing verified-return pulse')
            row.update(d1_fall_ms=match[0] if match else None,button_to_return_ms=wz-match[0] if match else None,restore_ms=cz-wz)
            long_sleep |= wz-wa>=12000
        rows.append(row);print(' ',row)
    require(long_sleep,'no completed sleep beyond 12 seconds')
    require(held,'no active LOW hold of at least two seconds demonstrated')
    if good:print(('QUALIFIED PASS' if qualified else 'PASS')+' — repeated GPIO wake, held-button active and five-second return to STOP; final sleep remains open')
    else:print('NOT PASS — retain recording; do not infer missing returns')
    return good,rows

def analyze(path,allow=False,output=None,minimum=3):
    t,c,d=load(path);print(f'\n{path}: {len(t)} rows; {sum("-" in s for s in d)} missing digital; {sum("X" in s for s in d)} ambiguous')
    good,rows=check(t,c,d,allow,minimum)
    if rows and output:
        with (output/(path.stem+'_cycles.csv')).open('w',newline='') as f:
            w=csv.DictWriter(f,fieldnames=list(rows[0]));w.writeheader();w.writerows(rows)
    return good

def main():
    a=argparse.ArgumentParser(description=__doc__);a.add_argument('csv',nargs='+',type=Path);a.add_argument('--allow-isolated-marker-gaps',action='store_true');a.add_argument('--output-dir',type=Path);a.add_argument('--minimum-cycles',type=int,default=3);args=a.parse_args()
    if args.minimum_cycles<1:a.error('minimum cycles must be positive')
    if args.output_dir:args.output_dir.mkdir(parents=True,exist_ok=True)
    good=True
    for p in args.csv:
        try:good=analyze(p,args.allow_isolated_marker_gaps,args.output_dir,args.minimum_cycles) and good
        except (ValueError,OSError,KeyError,IndexError) as e:print(p,'ERROR',e);good=False
    return 0 if good else 1
if __name__=='__main__':sys.exit(main())
