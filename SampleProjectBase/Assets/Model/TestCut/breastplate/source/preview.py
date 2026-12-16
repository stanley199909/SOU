import bpy,sys,os
from mathutils import Vector
bpy.ops.wm.read_factory_settings(use_empty=True)
dummy,out=sys.argv[-2:]
for path in [dummy,os.path.join(out,'Breastplate.obj')]:bpy.ops.wm.obj_import(filepath=path)
s=bpy.context.scene
m=bpy.data.materials.new('Steel');m.use_nodes=True
n=m.node_tree;bs=n.nodes.get('Principled BSDF')
tex=n.nodes.new('ShaderNodeTexImage');tex.image=bpy.data.images.load(os.path.join(out,'Breastplate_BaseColor.png'))
n.links.new(tex.outputs[0],bs.inputs['Base Color'])
bs.inputs['Metallic'].default_value=.68;bs.inputs['Roughness'].default_value=.38
bpy.data.objects['Breastplate'].data.materials.append(m)
s.world=bpy.data.worlds.new('Studio');s.world.color=(.065,.078,.098)
s.render.engine='CYCLES';s.cycles.samples=4;s.cycles.use_denoising=True
s.render.resolution_x=s.render.resolution_y=800
c=Vector((0,0,1.12))
def aim(o,pos):
 o.location=Vector(pos);o.rotation_euler=(c-o.location).to_track_quat('-Z','Y').to_euler()
for pos,power,size in [((-2,-2,3.5),155,2),((2,-1,2),65,1.5),((1,2,3),190,1)]:
 bpy.ops.object.light_add(type='AREA');l=bpy.context.object;l.data.energy=power;l.data.shape='DISK';l.data.size=size;aim(l,pos)
bpy.ops.object.camera_add();s.camera=cam=bpy.context.object;cam.data.type='ORTHO';cam.data.ortho_scale=1.09
for name,pos in [('front',(0,-4,1.12)),('side',(4,0,1.12)),('angle',(3,-3,1.65))]:
 aim(cam,pos);s.render.filepath=os.path.join(out,name+'.png');bpy.ops.render.render(write_still=True)

