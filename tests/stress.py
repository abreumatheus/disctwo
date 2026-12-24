"""Stress clips aimed at the decoder's weak spots -> build/<name>.wav"""
import numpy as np,wave
g=np.random.default_rng(11)
def save(name,x,sr=44100):
    w=wave.open('build/%s.wav'%name,'wb'); w.setparams((2,2,sr,len(x),'NONE','')); w.writeframes((np.clip(x,-1,1)*32767).astype('<i2').tobytes()); w.close()
sr=44100; n=int(sr*2.5); t=np.arange(n)/sr
# clicks every ~30 ms over a pad: forces short blocks in most granules
x=.05*np.sin(2*np.pi*330*t); 
for k in range(0,n-3000,1370): m=2500; x[k:k+m]+=.7*g.standard_normal(m)*np.exp(-np.arange(m)/90)
save('transient',np.stack([x,.8*np.roll(x,9)],1))
# near-mono loud "mastered" mix driven into clipping: mid/side, output clamping
y=sum(np.sin(2*np.pi*f*t+np.sin(2*np.pi*3*t))/(1+i*.4) for i,f in enumerate((55,110,220,331,440,662,1320,2640,5280,9000)))+.4*g.standard_normal(n)
y=np.tanh(y*1.3)*1.05; save('loud',np.stack([y,y*.97+.02*g.standard_normal(n)],1))
# full-scale pure tone, quiet passage, silence: scaling extremes
z=np.concatenate([.98*np.sin(2*np.pi*997*t[:n//3]),.002*np.sin(2*np.pi*440*t[:n//3])+.0005*g.standard_normal(n//3),np.zeros(n//3)]); save('extremes',np.stack([z,z[::-1]],1))
save('noise',.35*g.standard_normal((n,2)))
u=np.arange(int(48000*2.5))/48000; v=.3*sum(np.sin(2*np.pi*f*u*(1+.02*u))/(i+1) for i,f in enumerate((130,261,392,1046,3135,7000)))+.05*g.standard_normal(len(u)); save('rate48',np.stack([v,.7*v[::-1]],1),48000)
# left = -right, loud: the FLAC side channel needs all 17 bits
q=np.tanh(1.4*sum(np.sin(2*np.pi*f*t+i) for i,f in enumerate((55,82,220,447,1310,3900)))+.2*g.standard_normal(n)); save('anti',np.stack([q,-q*.98+.01*g.standard_normal(n)],1))
