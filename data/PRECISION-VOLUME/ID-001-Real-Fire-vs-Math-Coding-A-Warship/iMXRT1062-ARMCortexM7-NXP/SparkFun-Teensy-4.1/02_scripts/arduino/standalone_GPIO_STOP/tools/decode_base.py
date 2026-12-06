#!/usr/bin/env python3
"""Decode v6.3.3 D7 reports and measure the D0 WFI-boundary plateau from PPK2 CSV.
Standard library only. Reports are not proof of STOP: this version uses WAIT (LPM=1).
"""
import argparse,csv,statistics,sys
from pathlib import Path
MASK=0xffffffff

def hash_words(w):
    h=2166136261
    for x in w:h=((h^x)*16777619)&MASK
    return h

def runs(t,s,bit):
    out=[];start=0;level=s[0][bit]
    for i in range(1,len(s)):
        v=s[i][bit]
        if v!=level:
            out.append((level,t[start],t[i],start,i));start=i;level=v
    out.append((level,t[start],t[-1]+1,start,len(s)))
    return out

def resolve_transition_x(s, bit=7, toward_next=True):
    """Resolve only single-sample X between opposite known levels.
    Do not fill longer unknown intervals or unknowns between identical levels.
    The frame decoder still checks timing, magic and checksum.
    """
    out=list(s); count=0
    for i in range(1,len(s)-1):
        if s[i][bit]=='X' and {s[i-1][bit],s[i+1][bit]}=={'0','1'}:
            level=s[i+1 if toward_next else i-1][bit]
            out[i]=s[i][:bit]+level+s[i][bit+1:]; count+=1
    return out,count

def decode(t,s):
    r=runs(t,s,7);frames=[];errors=[]
    for i,(level,a,b,_,_) in enumerate(r):
        if level!='1' or not 175<=b-a<=225:continue
        if i+1>=len(r) or r[i+1][0]!='0' or not 45<=r[i+1][2]-r[i+1][1]<=80:continue
        try:
            bits=[];last=None
            for j in range(512):
                k=i+2+2*j
                if k+1>=len(r):raise ValueError('truncated frame')
                hi,lo=r[k:k+2]
                if hi[0]!='1' or lo[0]!='0':raise ValueError('invalid digital level')
                width=hi[2]-hi[1]
                if 3<=width<=8:bit=0
                elif 12<=width<=18:bit=1
                else:raise ValueError(f'invalid pulse width {width} ms')
                if last is not None and not 16<=hi[1]-last<=25:raise ValueError('invalid bit spacing')
                last=hi[1];bits.append(bit)
            w=[sum(bits[k+j]<<j for j in range(32)) for k in range(0,512,32)]
            if w[0]!=0x6330b001 or hash_words(w[:15])!=w[15]:raise ValueError('magic/checksum mismatch')
            frames.append((a,w))
        except ValueError as e:errors.append(f'{a} ms: {e}')
    return frames,errors

