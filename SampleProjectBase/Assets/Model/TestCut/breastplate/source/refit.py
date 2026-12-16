"""Blender -b --disable-autoexec -P refit.py -- breastplateV2.0.blend Medieval_Combat_Dummy.obj output_dir params.json"""
import bpy,bmesh,math,sys,json,os
import numpy as np
from mathutils import Vector
from mathutils.bvhtree import BVHTree
src,dummy,out,config=sys.argv[sys.argv.index('--')+1:]
P=json.load(open(config))
bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.wm.obj_import(filepath=dummy)
sc=bpy.context.scene
with bpy.data.libraries.load(src,link=False) as (lib,dst):dst.objects=['Cube']
original=dst.objects[0]
materials=list(original.data.materials)
# Rebuild the cuirass, collar, leather piping and two pauldrons on independent grids.
# Geometry in mm, +Z up. Winding follows azimuth then height.
V=[]; F=[]; UV=[]; M=[]; boundary={}
def point(p):
 V.append(Vector(p)*.001)
 return len(V)-1
def quad(ids,uv,mat):
 F.append(ids);UV.append(uv);M.append(mat)
 for a,b in zip(ids,ids[1:]+ids[:1]):
    if (b,a) in boundary:del boundary[b,a]
    else:boundary[a,b]=True
N=P['sections']; rings=P['rings_z_halfwidth_depth_mm']
cy=P['center_y_mm']
def power(x):return math.copysign(abs(x)**P['exponent'],x)
def chest(i,j):
 t=math.tau*i/N
 z,x,y=rings[j]
 ridge=max(0,math.cos(t))**36
 return (x*power(math.sin(t)),cy-y*power(math.cos(t))-ridge*(12 if j<18 else 0),z)
grid=[[point(chest(i,j)) for i in range(N)] for j in range(len(rings))]
def opening(i,j):
 k=j-P['opening_start']
 return 0<=k<len(P['opening_half_segments']) and abs((i+.5)%(N//2)-N//4)<P['opening_half_segments'][k]
# Split the two continuous strips at the back. Reserve the armhole in the inner strip for the cut sample.
def atlas(i,j,inner):
 y=np.interp(j,[0,9,11,15,17,21],[.408,.62,.646,.783,.813,.87]) if inner else .054+.339*j/21
 return (.009+.982*i/N,y)
for j in range(len(grid)-1):
 for i in range(N):
    if opening(i,j):continue
    a=(i+N//2)%N;b=(a+1)%N
    trim=any(opening(i+di,j+dj) for di,dj in [(1,0),(-1,0),(0,1),(0,-1)])
    mat=2 if j in (1,5,19) else 1 if trim or j in (0,4,6,18,20) else 0
    quad([grid[j][a],grid[j][b],grid[j+1][b],grid[j+1][a]],[[atlas(u,v,s) for u,v in [(i,j),(i+1,j),(i+1,j+1),(i,j+1)]] for s in range(2)],mat)
# Arched shoulder plates above the timber. The lower lips curl outward.
profile=P['shoulder_x_top_radius_drop_mm']
arcs=16
for part,side in enumerate([-1,1]):
 g=[]
 for x,z,r,h in profile:
    row=[]
    for i in range(arcs+1):
        t=(i/arcs-.5)*math.pi*side
        row.append(point((side*x,r*math.sin(t),z-h*(1-math.cos(t)))))
    g.append(row)
 for j in range(len(g)-1):
    for i in range(arcs):
        def capuv(u,v,s):return (.009+(2*part+s)*.246+.231*u/arcs,.883+.109*v/(len(g)-1))
        quad([g[j][i],g[j+1][i],g[j+1][i+1],g[j][i+1]],[[capuv(u,v,s) for u,v in [(i,j),(i,j+1),(i+1,j+1),(i+1,j)]] for s in range(2)],1 if j in (0,7) or i in (0,15) else 0)
# Fair the stair steps of the openings on the underlying superellipse.
for _ in range(1):
 adj={}
 for a,b in boundary:
    adj.setdefault(a,[]).append(b);adj.setdefault(b,[]).append(a)
 updates={}
 for k,nb in adj.items():
    if k>=N*len(grid) or not 8<=k//N<=18:continue
    updates[k]=V[k]*.64+sum((V[v] for v in nb),Vector())*.18
 for k,p in updates.items():V[k]=p
# Average adjacent normals, correct for the projected thickness at corners.
normals=[[] for p in V]
for f in F:
 a,b,c,d=[V[k] for k in f]
 n=(c-a).cross(d-b).normalized()
 for k in f:normals[k].append(n)
L=len(V)
for p,ns in zip(V[:],normals):
 n=sum(ns,Vector()).normalized()
 V.append(p+n*(.001*P['thickness_mm']/max(.8,min((n.dot(x) for x in ns),default=1))))
faces=[];coords=[];mats=[]
def emit(f,uv,m):
 for tri in [(0,1,2),(0,2,3)]:
    faces.append([f[k] for k in tri]);coords.append([uv[k] for k in tri]);mats.append(m)
for f,(inner,outer),mat in zip(F,UV,M):
 emit([k+L for k in f],outer,mat)
 emit(f[::-1],inner[::-1],mat)
# Pack rim quads into the top strip.
for k,(a,b) in enumerate(boundary):
 x=.006+(k%64)*.0155;y=.004+(k//64)*.011
 emit([a,b,b+L,a+L],[(x,y),(x+.011,y),(x+.011,y+.006),(x,y+.006)],1)
print('rims',len(boundary))
mesh=bpy.data.meshes.new('Breastplate');mesh.from_pydata(V,[],faces);mesh.update()
o=bpy.data.objects.new('Breastplate',mesh);sc.collection.objects.link(o)
uv=mesh.uv_layers.new(name='BakeUV')
for i,tri in enumerate(coords):
 for k,(x,y) in enumerate(tri):uv.data[3*i+k].uv=(x,1-y)
bm=bmesh.new();bm.from_mesh(mesh)
bmesh.ops.delete(bm,geom=[v for v in bm.verts if not v.link_faces],context='VERTS')
bm.to_mesh(mesh);bm.free();mesh.update()
bpy.ops.object.select_all(action='DESELECT');o.select_set(True);bpy.context.view_layer.objects.active=o
bpy.ops.wm.obj_export(filepath=os.path.join(out,'Breastplate.obj'),export_selected_objects=True,export_uv=True,export_normals=True,export_materials=False,export_triangulated_mesh=True)




# Bake Rafilly's packed color maps into the nonoverlapping chart grid, in sRGB.
S=P['texture_size']
def pixels(im):
 a=np.empty(im.size[0]*im.size[1]*4,np.float32);im.pixels.foreach_get(a)
 return a.reshape(im.size[1],im.size[0],4)[::-1,:,:3]
textures=[]
for mat in materials[:3]:
 im=next(n.image for n in mat.node_tree.nodes if n.type=='TEX_IMAGE' and n.image and '_Color' in n.image.name)
 textures.append(pixels(im))
img=np.zeros((S,S,4),np.float32);img[:,:,3]=1
used=np.zeros((S,S),bool)
for tri,mat in zip(coords,mats):
 q=np.array(tri)*S
 x,y=np.floor(q.min(0)).astype(int);X,Y=np.ceil(q.max(0)).astype(int)
 yy,xx=np.mgrid[y:Y,x:X]
 u,v=np.linalg.solve((q[1:]-q[0]).T,np.stack([xx.ravel()+.5-q[0,0],yy.ravel()+.5-q[0,1]]))
 mask=((u>=-1e-7)&(v>=-1e-7)&(u+v<=1.0000001)).reshape(xx.shape)
 assert not np.any(used[yy,xx]&mask&(np.minimum(np.minimum(u,v),1-u-v).reshape(xx.shape)>1e-6))
 yy=yy[mask];xx=xx[mask];used[yy,xx]=True
 tex=textures[mat]
 img[yy,xx,:3]=tex[(yy*4)%len(tex),(xx*4)%tex.shape[1]]
for step in range(7):
 old=used.copy()
 for axis in (0,1):
    for shift in (-1,1):
        take=np.roll(old,shift,axis)&~used
        img[take]=np.roll(img,shift,axis)[take];used[take]=True
cx,cy=np.rint(np.array(P['cut_center'])*S).astype(int);half=round(.058*S)
patch=np.s_[cy-half:cy+half,cx-half:cx+half]
assert not used[patch].any()
img[patch][:,:,:3]=np.array(P['cut_rgb'])/255
# Store raw color bytes without a display transform.
target=bpy.data.images.new('Baked',width=S,height=S,alpha=False)
target.colorspace_settings.name='Non-Color'
target.pixels.foreach_set(img[::-1].ravel())
target.filepath_raw=os.path.join(out,'Breastplate_BaseColor.png');target.file_format='PNG';target.save()
print('Cut swatch',cx,cy,half)

