import bpy,bmesh,sys,numpy as np
from mathutils.bvhtree import BVHTree
from mathutils import Vector
bpy.ops.wm.read_factory_settings(use_empty=True)
for path in sys.argv[-2:]:bpy.ops.wm.obj_import(filepath=path)
def data(name):
 o=bpy.data.objects[name];bm=bmesh.new();bm.from_mesh(o.data);bm.transform(o.matrix_world)
 bm.faces.ensure_lookup_table()
 return bm,BVHTree.FromBMesh(bm)
b,t=data('Breastplate')
bad=[(i,j) for i,j in t.overlap(t) if i<j and not set(b.faces[i].verts).intersection(b.faces[j].verts)]
print('self',len(bad),'volume',b.calc_volume(signed=True))
if bad:
 p=np.array([b.faces[i].calc_center_median() for pair in bad for i in pair]);print(p.min(0),p.max(0))

# Exact minimum between disjoint triangulations occurs at a vertex/face or an edge/edge pair.
def edges(mesh):
 return np.array([[v.co[:] for v in e.verts] for e in mesh.edges])
def clearance(d,u):
 assert not t.overlap(u)
 best=min(min(t.find_nearest(v.co)[3] for v in d.verts),min(u.find_nearest(v.co)[3] for v in b.verts))
 a=edges(b);lo=a.min(1);hi=a.max(1)
 def dot(x,y):return (x*y).sum(-1)
 for e in edges(d):
    ids=np.flatnonzero(((hi>=e.min(0)-best)&(lo<=e.max(0)+best)).all(1))
    if not len(ids):continue
    p,q=a[ids].transpose(1,0,2);r,s=e
    x=q-p;y=s-r;z=r-p
    n=np.cross(x,y);den=dot(n,n)
    with np.errstate(invalid='ignore',divide='ignore'):
        h=dot(np.cross(z,y),n)/den;k=dot(np.cross(z,x),n)/den
    ok=(h>0)&(h<1)&(k>0)&(k<1)
    if ok.any():best=min(best,np.min(abs(dot(n,z)[ok])/np.sqrt(den[ok])))
 return best
assert not bad and all(e.is_manifold and e.is_contiguous for e in b.edges)
for name in ['Torso','Hips','Head']:
 d,u=data(name)
 dist=clearance(d,u);print(name,'surface clearance mm',round(dist*1000,4));assert dist>=.005
 if name=='Torso':
    # Include entire triangles touching the arm region, even across its boundary.
    for side in [-1,1]:
        faces=[f for f in d.faces if max(side*v.co.x for v in f.verts)>.28]
        arm=bmesh.new();vs={v:arm.verts.new(v.co) for v in set(v for f in faces for v in f.verts)}
        for f in faces:arm.faces.new([vs[v] for v in f.verts])
        dist=clearance(arm,BVHTree.FromBMesh(arm));print('arm',side,'surface clearance mm',round(dist*1000,4));assert dist>=.015

