import bpy, sys, os
# usage: blender -b --disable-autoexec fitted.blend -P bake_export.py -- out_dir tex_size
a = sys.argv[sys.argv.index("--") + 1:]
OUT, SIZE = a[0], int(a[1])
os.makedirs(OUT, exist_ok=True)
o = bpy.data.objects["Breastplate"]
for x in bpy.context.scene.objects: x.select_set(False)
o.select_set(True); bpy.context.view_layer.objects.active = o

# new non-overlapping UV for the baked image; shading keeps reading the original (render) UV
src_name = o.data.uv_layers[0].name
bake_uv = o.data.uv_layers.new(name="BakeUV")
o.data.uv_layers[src_name].active_render = True
o.data.uv_layers.active = bake_uv
bpy.ops.object.mode_set(mode='EDIT')
bpy.ops.mesh.select_all(action='SELECT')
bpy.ops.uv.smart_project(angle_limit=1.15, island_margin=0.01)
bpy.ops.object.mode_set(mode='OBJECT')

img = bpy.data.images.new("Breastplate_BaseColor", SIZE, SIZE, alpha=False)
for mat in o.data.materials:
    if not mat: continue
    nt = mat.node_tree
    bsdf = next((n for n in nt.nodes if n.type == 'BSDF_PRINCIPLED'), None)
    out = next((n for n in nt.nodes if n.type == 'OUTPUT_MATERIAL' and n.is_active_output), None) \
          or next(n for n in nt.nodes if n.type == 'OUTPUT_MATERIAL')
    emit = nt.nodes.new('ShaderNodeEmission')
    bc = bsdf.inputs['Base Color']
    if bc.is_linked: nt.links.new(bc.links[0].from_socket, emit.inputs['Color'])
    else: emit.inputs['Color'].default_value = bc.default_value
    nt.links.new(emit.outputs['Emission'], out.inputs['Surface'])
    tn = nt.nodes.new('ShaderNodeTexImage'); tn.image = img
    nt.nodes.active = tn
    print("MAT", mat.name, "basecolor linked", bc.is_linked)

sc = bpy.context.scene
sc.render.engine = 'CYCLES'
sc.cycles.device = 'CPU'
sc.cycles.samples = 1
sc.render.bake.margin = 8
bpy.ops.object.bake(type='EMIT')
img.filepath_raw = os.path.join(OUT, "Breastplate_BaseColor.png")
img.file_format = 'PNG'
img.save()
print("BAKED", img.filepath_raw)

# export: only the baked UV, no materials (the game assigns its own)
o.data.uv_layers.remove(o.data.uv_layers[src_name])
o.data.materials.clear()
o.data.name = "Breastplate"
bpy.ops.wm.obj_export(filepath=os.path.join(OUT, "Breastplate.obj"), export_selected_objects=True,
                      export_uv=True, export_normals=True, export_materials=False, export_triangulated_mesh=True)
print("EXPORTED")

