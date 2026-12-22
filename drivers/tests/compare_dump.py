#!/usr/bin/env python3
"""compare_dump.py DUMP WAV: finds a 44100 Hz stereo 16-bit WAV in a PT_AUDIO_DUMP and says how much of it is exact and in order."""
import sys, wave
d=open(sys.argv[1],'rb').read(); w=wave.open(sys.argv[2]); s=w.readframes(w.getnframes())
print('dump',len(d)//4,'frames; wav',len(s)//4,'frames')
B=256; runs=[]; i=0; at=0
while i+B<=len(s):
    j=d.find(s[i:i+B],at)
    while j>=0 and j%4: j=d.find(s[i:i+B],j+1)
    if j<0: i+=4 if not runs or runs[-1][3] else B; 
    if j<0:
        if runs: runs[-1][3]=False
        i+=B; continue
    n=0
    m=min(len(s)-i,len(d)-j)
    lo,hi=B,m
    while lo<hi:
        k=(lo+hi+1)//2
        if s[i:i+k]==d[j:j+k]: lo=k
        else: hi=k-1
    runs.append([i//4,j//4,lo//4,True]); i+=lo&~3; at=j+lo
for r in runs[:12]: print('wav frame %d at dump frame %d: %d exact frames'%tuple(r[:3]))
print(len(runs),'runs, exact',sum(r[2] for r in runs))
nz=[k for k in range(0,len(d),4) if d[k:k+4]!=b'\0'*4]; print('first sound',nz[0]//4 if nz else None,'last',nz[-1]//4 if nz else None)
