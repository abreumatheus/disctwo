"""Compare decoder output with a reference decode: python3 tests/cmp.py out.pcm ref.pcm"""
import sys,numpy as np
a=np.fromfile(sys.argv[1],'<i2').reshape(-1,2).astype(float); b=np.fromfile(sys.argv[2],'<i2').reshape(-1,2).astype(float)
off=2257 if len(sys.argv)<4 else int(sys.argv[3])      # LAME delay: ffmpeg trims it, we do not
a=a[max(0,off):]; b=b[max(0,-off):]; n=min(len(a),len(b)); a=a[:n]; b=b[:n]; d=a-b
snr=lambda s,e:10*np.log10((s**2).sum()/max((e**2).sum(),1e-9))
print("offset %d, %d samples, SNR %.1f dB, error rms %.2f LSB, max %d"%(off,n,snr(b,d),(d**2).mean()**.5,abs(d).max()))
seg=[snr(b[i:i+1152],d[i:i+1152]) for i in range(0,n-1152,1152)]; print("per-frame SNR min %.1f median %.1f"%(min(seg),np.median(seg)))
F=lambda x:(abs(np.fft.rfft(x[:n//2048*2048,0].reshape(-1,2048)*np.hanning(2048)))**2).mean(0)
B,D=F(b),F(d); print("SNR by band (kHz):",' '.join("%g-%g:%.0f"%(l,h,10*np.log10(B[int(l/22.05*1024):int(h/22.05*1024)].sum()/D[int(l/22.05*1024):int(h/22.05*1024)].sum())) for l,h in ((.05,.7),(.7,1.4),(1.4,2.8),(2.8,5.5),(5.5,11),(11,16),(16,19.5))))
assert snr(b,d)>55,'sound differs'
