"""Float proof that the GTE-friendly factorisation equals the textbook MP3 synthesis."""
import numpy as np
from numpy import pi, cos, sin, exp
rng=np.random.default_rng(1)
# --- DCT-IV(18) = twiddle, complex DFT9, twiddle
X=rng.standard_normal(18); N=18
Yref=np.array([sum(X[k]*cos(pi/72*(2*j+1)*(2*k+1)) for k in range(18)) for j in range(18)])
n=np.arange(9); z=(X[2*n]+1j*X[17-2*n])*exp(-1j*pi*(4*n+1)/(4*N))
Z=np.array([sum(z*exp(-2j*pi*n*k/9)) for k in range(9)])
for name,ph in (("k/N",lambda k:exp(-1j*pi*k/N)),("4k+1",lambda k:exp(-1j*pi*(4*k+1)/(4*N)))):
    y=Z*np.array([ph(k) for k in range(9)]); Y=np.zeros(18); Y[2*n]=y.real; Y[17-2*n]=-y.imag
    print("dct4 post twiddle",name,np.abs(Y-Yref).max())
# --- 36-pt IMDCT from DCT-IV symmetry
x=np.array([sum(X[k]*cos(pi/72*(2*i+1+18)*(2*k+1)) for k in range(18)) for i in range(36)])
s=np.concatenate([Yref[9:18],-Yref[17:8:-1],-Yref[8::-1],-Yref[0:9]]); print("imdct36",np.abs(x-s).max())
xs=X[:6]; U=np.array([sum(xs[k]*cos(pi/24*(2*j+1)*(2*k+1)) for k in range(6)) for j in range(6)])
x12=np.array([sum(xs[k]*cos(pi/24*(2*i+1+6)*(2*k+1)) for k in range(6)) for i in range(12)])
print("imdct12",np.abs(x12-np.concatenate([U[3:6],-U[5:2:-1],-U[2::-1],-U[0:3]])).max())
# --- polyphase via C_m = DCT-II
S=rng.standard_normal(32); V=np.array([sum(S[k]*cos((16+i)*(2*k+1)*pi/64) for k in range(32)) for i in range(64)])
C=np.array([sum(S[k]*cos(m*(2*k+1)*pi/64) for k in range(32)) for m in range(33)])
print("V lo",np.abs(V[:16]-C[16:32]).max(),"V hi",np.abs(V[32:49]+C[16::-1]).max(),np.abs(V[49:64]+C[1:16]).max(), np.abs(V[17:32]+C[31:16:-1]).max())
