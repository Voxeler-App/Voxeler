# Looks at what the plugin made of the scene in tests/plugin_scene.cpp.
extends SceneTree

var failures := 0

func check(fine: bool, what: String) -> void:
	if fine: return
	failures += 1
	printerr("not true: ", what)

func _init() -> void:
	var packed := load("res://block.vxlr") as PackedScene
	check(packed != null, "the file is a scene")
	if packed: look_at_scene(packed.instantiate())
	print("failures: ", failures)
	quit(1 if failures else 0)

func look_at_scene(scene: Node3D) -> void:
	get_root().add_child(scene)
	check(scene.name == "block", "the scene has the name of the file")
	var blocks := scene.find_children("*", "MeshInstance3D")
	check(blocks.size() == 2, "each object has one node")
	var moving := scene.get_node("Blöck") as MeshInstance3D
	var still := blocks.filter(func(b: Node) -> bool: return b != moving)[0] as MeshInstance3D
	check(moving.mesh == still.mesh, "copies share their mesh")
	check(moving.mesh.get_aabb().is_equal_approx(AABB(Vector3(-0.2, 0, -0.2), Vector3(0.4, 0.2, 0.4))), "a voxel is 0.1 m, feet at the origin")
	look_at_mesh(moving.mesh)
	look_at_animation(scene.get_node("AnimationPlayer"), moving, still)

func look_at_mesh(mesh: ArrayMesh) -> void:
	check(mesh.get_surface_count() == 1, "a block without glass has one surface")
	var arrays := mesh.surface_get_arrays(0)
	var points: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
	var normals: PackedVector3Array = arrays[Mesh.ARRAY_NORMAL]
	var indices: PackedInt32Array = arrays[Mesh.ARRAY_INDEX]
	check(indices.size() == 36, "12 triangles")
	for i in range(0, indices.size(), 3):
		var a := points[indices[i]]
		var side := (points[indices[i + 2]] - a).cross(points[indices[i + 1]] - a)
		check(side.dot(normals[indices[i]]) > 0, "front sides are clockwise")
	var material := mesh.surface_get_material(0) as StandardMaterial3D
	check(material.albedo_texture != null and material.roughness_texture != null and not material.emission_enabled, "the material has its textures")

func look_at_animation(player: AnimationPlayer, moving: MeshInstance3D, still: MeshInstance3D) -> void:
	var animation := player.get_animation("animation")
	check(is_equal_approx(animation.length, 2.25), "9 frames at 4 per second")
	check(animation.loop_mode == Animation.LOOP_LINEAR, "it loops")
	player.play("animation")
	var solid := moving.mesh
	var where := still.position
	for frame in 9:
		player.seek((frame + 0.5) / 4.0, true)
		check(is_equal_approx(moving.position.y, 0.5 if frame >= 4 else 0.0), "height at frame %d" % frame)
		check((moving.mesh != solid) == (frame >= 8), "mesh at frame %d" % frame)
		check(moving.visible and still.position == where and still.mesh == solid, "the copy stays at frame %d" % frame)
	check((moving.mesh.surface_get_material(0) as StandardMaterial3D).transparency == BaseMaterial3D.TRANSPARENCY_ALPHA, "the last look is glass")
