# Usage: radiograph_strain.py
# What a few radiographs of a later state tell of an even strain, the first state being a full scan.
import numpy as np
from scipy.ndimage import gaussian_filter, affine_transform
rng=np.random.default_rng(1); N=96
g=np.indices((N,)*3).astype(float)-(N-1)/2          # z (axis), y, x
r=np.hypot(g[1],g[2]); body=1/(1+np.exp((r-32)/1.0))*(np.abs(g[0])<40)
f=gaussian_filter(rng.normal(size=(N,)*3),1.8); f=body*(1+0.35*f/f.std())
grad=np.gradient(f)
names=['ezz','eyy','exx','ezy','ezx','eyx','rz','ry','rx','tz','ty','tx']
def G(k):
    A=np.zeros((3,3)); t=np.zeros(3)
    if k<3: A[k,k]=1
    elif k<6: a,b=[(0,1),(0,2),(1,2)][k-3]; A[a,b]=A[b,a]=1     # tensor shear
    elif k<9: a,b=[(1,2),(0,2),(0,1)][k-6]; A[a,b]=1; A[b,a]=-1
    else: t[k-9]=1
    return A,t
def field(p):
    A=sum(p[k]*G(k)[0] for k in range(12)); t=sum(p[k]*G(k)[1] for k in range(12)); return A,t
def turn(v,deg):
    c,s=np.cos(np.radians(deg)),np.sin(np.radians(deg)); R=np.array([[1,0,0],[0,c,-s],[0,s,c]]); m=(N-1)/2*np.ones(3)
    return affine_transform(v,R,m-R@m,order=3)
def look(v,deg): return turn(v,deg).sum(1)               # along y after turning
def moved(p):
    A,t=field(p); B=np.linalg.inv(np.eye(3)+A); m=(N-1)/2*np.ones(3); return affine_transform(f,B,m-B@(m+t),order=5)
change=[]
for k in range(12):
    A,t=G(k); u=[sum(A[a,b]*g[b] for b in range(3))+t[a] for a in range(3)]
    change.append(-sum(u[a]*grad[a] for a in range(3)))
full=look(f,0).max()
def sens(angles): return np.concatenate([np.stack([look(c,a).ravel() for c in change],1) for a in angles])
def rays(v,deg,far=None):
    w=turn(v,deg)
    if far is None: return w.sum(1)
    # each layer along the beam enlarged by how near the source it is
    out=np.zeros((N,N)); m=(N-1)/2
    for j in range(N):
        k=(far+(j-m))/far; out+=affine_transform(w[:,j,:],np.eye(2)*k,np.array([m,m])*(1-k),order=1)
    return out
true=np.array([.010,-.003,-.004,.001,-.002,.0015,.004,-.003,.002,.6,-.4,.5]); v=moved(true)
def solve(angles,taken,far=None,taken_far=None,gain=1,level=0,fit=False):
    seen=[(gain*rays(v,b,taken_far)+level*full+rng.normal(0,.005*full,(N,N))).ravel() for b in taken]
    J=np.concatenate([np.stack([rays(c,a,far).ravel() for c in change],1) for a in angles]); n=len(angles)
    if fit:
        E=np.zeros((n*N*N,2*n))
        for i,a in enumerate(angles):
            E[i*N*N:(i+1)*N*N,2*i]=rays(f,a,far).ravel()/full; E[i*N*N:(i+1)*N*N,2*i+1]=1
        J=np.hstack([J,E])
    q=np.zeros(J.shape[1]); y=np.concatenate(seen)
    for it in range(10):
        now=moved(q[:12]); model=np.concatenate([rays(now,a,far).ravel() for a in angles])
        if fit: model=model+E@q[12:]
        d=np.linalg.lstsq(J,y-model,rcond=1e-6)[0]; q+=d
        if np.abs(d[:12]).max()<1e-6: break
    return np.round(1e6*(q[:6]-true[:6])).astype(int),round(float((y-model).std()/(.005*full)),2)
two=[0,90]
for name,arg in [('ideal',dict(angles=two,taken=two)),
 ('second angle 0.5 deg wrong',dict(angles=two,taken=[0,90.5])),
 ('both 0.5 deg wrong alike',dict(angles=two,taken=[.5,90.5])),
 ('source 2 % brighter',dict(angles=two,taken=two,gain=1.02)),
 ('  and fitted',dict(angles=two,taken=two,gain=1.02,fit=True)),
 ('scatter 3 % of full',dict(angles=two,taken=two,level=.03)),
 ('  and fitted',dict(angles=two,taken=two,level=.03,gain=1.02,fit=True)),
 ('cone, taken as cone',dict(angles=two,taken=two,far=400,taken_far=400)),
 ('cone, distance 1 % wrong',dict(angles=two,taken=two,far=400,taken_far=404)),
 ('cone, taken as parallel',dict(angles=two,taken=two,taken_far=400)),
 ('cone, one radiograph',dict(angles=[0],taken=[0],far=400,taken_far=400))]:
    print(name.ljust(30),*solve(**arg),flush=True)
