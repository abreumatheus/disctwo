"""Sound output stage: run it in the simulator, rebuild the signal the SPU would play and compare. Usage: python3 tests/out.py"""
import subprocess as sp,sys,os,re,numpy as np
os.chdir(os.path.dirname(os.path.abspath(__file__))+'/..')
r=sp.run('./build.sh DEFS="-DDUMP -DONLY=2" B=build/out >build/out.log 2>&1 && ./run.sh build/out -o build/out.bin',shell=True,capture_output=True,text=True); print(r.stdout+'\n'.join(l for l in r.stderr.split('\n') if 'hazard' in l.lower())); assert r.returncode==0,open('build/out.log').read()[-2000:]
G=int(re.search(r'OUT_GAIN (\d+)',open('src/spu/out_gain.h').read())[1])/16384; N=1008
w=np.fromfile('build/out.bin','<u4'); pcm=w[:N+6].view('<i2').reshape(-1,2).astype(int); st=w[N+6:N+6+1152].view('u1').reshape(8,36,16)
assert (st[:,:,:2]==0).all(); nib=np.stack([st[:,:,2:]&15,st[:,:,2:]>>4],-1).reshape(8,N).astype(int); nib=(nib^8)-8
out=sum(nib[[k,k+4]]*16**k for k in range(4)).T                               # what the four voices add up to
taps=np.array([-.0141,.0745,-.3456,1.5713,-.3456,.0745,-.0141])*G
want=np.stack([np.convolve(pcm[:,c],taps,'valid') for c in (0,1)],1); e=out-want
print('against the exact filter: max error %.2f LSB, rms %.2f'%(abs(e).max(),e.std())); assert abs(e).max()<8
