"""Synthesise a dense 4 s stereo test clip (chords, drums, wide-band noise), then encode it as 320k MP3 and FLAC."""
import os,numpy as np,wave,subprocess as sp
os.makedirs('build',exist_ok=True)
sr=44100; n=sr*4; t=np.arange(n)/sr; g=np.random.default_rng(7); L=np.zeros(n); R=np.zeros(n)
for b,root in enumerate((110,87.31,130.81,98)):
    s=slice(b*sr,(b+1)*sr); u=np.arange(sr)/sr; env=np.minimum(1,u*200)*np.exp(-1.2*u)
    for m,p in ((1,0),(1.26,.4),(1.5,-.4),(2,.2),(3,-.7),(4,.7)):
        x=sum(np.sin(2*np.pi*root*m*h*u*(1+.0007*h)+h)/h for h in range(1,40) if root*m*h<17000)*env*.11
        L[s]+=x*(1-p)/2; R[s]+=x*(1+p)/2
for i in range(16):
    k=int(i*sr/4); m=min(sr//4,n-k); u=np.arange(m)/sr
    if i%2==0: x=.6*np.sin(2*np.pi*(45*u+6*(1-np.exp(-30*u))))*np.exp(-12*u); L[k:k+m]+=x; R[k:k+m]+=x
    else: L[k:k+m]+=.35*g.standard_normal(m)*np.exp(-22*u); R[k:k+m]+=.35*g.standard_normal(m)*np.exp(-22*u)
    h=.12*np.diff(g.standard_normal(m+1))*np.exp(-60*u); L[k:k+m]+=h; R[k:k+m]+=.6*h
L+=.02*g.standard_normal(n); R+=.02*g.standard_normal(n)
x=np.stack([L,R],1); x*=.89/np.abs(x).max()
w=wave.open('build/clip.wav','wb'); w.setparams((2,2,sr,n,'NONE','')); w.writeframes((x*32767).astype('<i2').tobytes()); w.close()
sp.run('lame --quiet -b 320 -m j -q 2 build/clip.wav build/clip.mp3 && ffmpeg -v error -y -i build/clip.wav -c:a flac -compression_level 5 build/clip.flac',shell=True,check=True)
