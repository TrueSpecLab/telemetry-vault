import contextlib,io,unittest
from pathlib import Path
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
import analyze_v641 as a

def fixture(mode=1,held=True,edge=True,missing_proof=False,short=False,bad_idle=False,no_final=False,reset=False):
    n=65001;d=[list('01000000') for _ in range(n)];c=[106.]*n
    def setbit(bit,l,r,v='1'):
        for j in range(l,r):d[j][bit]=v
    active=1000
    for i,dur in enumerate([15000 if not short else 8000,4000,4000,10000]):
        call=active+5000+(2000 if bad_idle and i==1 else 0)
        if i==1 and held:call+=3000
        wfi=call+4;end=wfi+dur;ret=end+4
        setbit(5,active,call);setbit(7,active,active+(300 if mode else 400) if i==0 else active+100) if not(missing_proof and i==2) else None
        if i==3:
            if not no_final:
                setbit(4,call,n);setbit(0,wfi,n);c[wfi:n]=[22.4]*(n-wfi)
            break
        setbit(4,call,ret);setbit(0,wfi,end);c[wfi:end]=[22.4]*dur
        if edge or i!=1:setbit(1,end-1,ret+3000 if i==0 and held else ret+1,'0')
        active=ret
        # 1 ms after active start for short tap release
        if i!=0 or not held:
            if edge or i!=1:setbit(1,end-1,ret,'0')
            setbit(1,ret,ret+1,'1')
        if reset and i==0:setbit(7,ret+500,ret+800)
    return list(range(n)),c,[''.join(x) for x in d]
class Tests(unittest.TestCase):
    def test_valid(self):
        for mode in (0,1):
            with self.subTest(mode=mode),contextlib.redirect_stdout(io.StringIO()) as out:self.assertTrue(a.check(*fixture(mode=mode))[0],out.getvalue())
    def test_reject(self):
        for kw in ('missing_proof','short','bad_idle','no_final','reset'):
            with self.subTest(kw=kw),contextlib.redirect_stdout(io.StringIO()) as out:self.assertFalse(a.check(*fixture(**{kw:True}))[0],out.getvalue())
        for kw in ('edge','held'):
            with self.subTest(kw=kw),contextlib.redirect_stdout(io.StringIO()) as out:self.assertFalse(a.check(*fixture(**{kw:False}))[0],out.getvalue())
    def test_fault_report(self):
        n=15000;d=[list('01000000') for _ in range(n)];c=[106.]*n
        def high(a,z):
            for i in range(a,z):d[i][7]='1'
        high(1000,1200);start=1260
        stage=0x641011D3;aux=0
        w=[a.LEGACY,a.ID|1,1,3,3,stage,stage^a.MASK,aux,aux^a.MASK,a.MASK,0,0,600000000,150000000,0]
        w.append(a.hash_words(w))
        for word in w:
            for k in range(32):high(start,start+(15 if word&(1<<k) else 5));start+=20
        bits=[''.join(x) for x in d]
        p,b,e=a.decode_frames(list(range(n)),bits)
        self.assertEqual(len(b),1);self.assertEqual(b[0][1],w);self.assertFalse(e)
        with contextlib.redirect_stdout(io.StringIO()) as out:self.assertFalse(a.check(list(range(n)),c,bits)[0],out.getvalue())
    def test_source(self):
        root=Path(__file__).resolve().parents[1]
        sketch=next(root.glob('TrueSpecLab*'))
        code='\n'.join(p.read_text() for p in sketch.iterdir() if p.suffix in ('.h','.cpp','.ino'))
        for banned in ('#include <Snooze.h>', 'hal_deepSleep(', 'tsl633_hal_patch_id', 'SnoozeTimer timer;', 'resetAt(0xF5)'):
            self.assertNotIn(banned,code)
        c=(sketch/'LowPowerController.cpp').read_text()
        sequence=['set_arm_clock(SLEEP_CPU)', 'CCM_CCGR1 = gate1Before & ~MASK1', 'RetentionStop::enter()', 'CCM_CCGR1 = (CCM_CCGR1 & ~MASK1)', 'set_arm_clock(savedCpu)']
        positions=[c.index(x) for x in sequence]
        self.assertEqual(positions,sorted(positions))
        d=(sketch/'RetentionStop.cpp').read_text()
        sequence=['GPC_IMR2 &= ~GPR_ERRATUM_MASK', 'CCM_CLPCR=stop_clpcr | CCM_CLPCR_LPM(2)', 'GPC_IMR2 |= GPR_ERRATUM_MASK', 'StopDiagnostics::captureEntry(CCM_CLPCR,SCB_SCR)', '"wfi\\n"', 'CCM_CLPCR=RUN_CLPCR', 'attachInterruptVector(IRQ_GPIO4_0_15,saved_vector)']
        positions=[''.join(d.split()).index(''.join(x.split())) for x in sequence]
        self.assertEqual(positions,sorted(positions))
        self.assertNotIn('patch_snooze',code)
    def test_old_fault_frame_recognised(self):
        n=15000;d=[list('01000000') for _ in range(n)];c=[106.]*n
        def high(a,z):
            for i in range(a,z):d[i][7]='1'
        high(1000,1200);start=1260
        stage=0x640011D3
        w=[0x6400B001,0x54536401,1,3,3,stage,stage^a.MASK,0,a.MASK,a.MASK,0,0,600000000,150000000,0]
        w.append(a.hash_words(w))
        for word in w:
            for k in range(32):high(start,start+(15 if word&(1<<k) else 5));start+=20
        bits=[''.join(x) for x in d]
        p,b,e=a.decode_frames(list(range(n)),bits)
        self.assertEqual(len(b),1);self.assertEqual(b[0][1],w);self.assertFalse(e)
        with contextlib.redirect_stdout(io.StringIO()):self.assertFalse(a.check(list(range(n)),c,bits)[0])
if __name__=='__main__':unittest.main(verbosity=2)
