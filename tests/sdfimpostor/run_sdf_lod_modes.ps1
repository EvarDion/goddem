$exe = "W:\Work\Godot\goddem\bin\godot.windows.editor.x86_64.mono.console.exe"
$proj = "W:\Work\Godot\animation-bench-webgpu"
& $exe --path $proj res://sdf_impostor_lod_modes_test.tscn --rendering-method forward_plus --rendering-driver vulkan --audio-driver Dummy 1> "W:\Work\Godot\.tmp\sdf_lod_modes_test.log" 2> "W:\Work\Godot\.tmp\sdf_lod_modes_test.err.log"
Write-Output "TEST_EXIT=$LASTEXITCODE"
