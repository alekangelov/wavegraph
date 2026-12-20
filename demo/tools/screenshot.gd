extends SceneTree
## Renders a scene and saves a PNG: godot --path demo -s res://tools/screenshot.gd -- <scene> <out.png> [seconds] [WxH]
func _init() -> void:
	var args := OS.get_cmdline_user_args()
	var scene: PackedScene = load(args[0])
	var size := Vector2i(1440, 900)
	if args.size() > 3:
		var p := args[3].split("x")
		size = Vector2i(int(p[0]), int(p[1]))
	root.size = size
	DisplayServer.window_set_size(size)
	var node := scene.instantiate()
	root.add_child(node)
	var wait := float(args[2]) if args.size() > 2 else 1.0
	await create_timer(wait).timeout
	if node.has_method("before_capture"):
		await node.before_capture()
	await process_frame
	await RenderingServer.frame_post_draw
	root.get_texture().get_image().save_png(args[1])
	print("saved ", args[1])
	quit()
