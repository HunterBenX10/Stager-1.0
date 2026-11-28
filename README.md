<p align="center"><img src="assets/logo_256.png" width="160" alt="Stager logo"></p>

# Stager

**Version 0.14.1.** New here? Start with the [Beginner's Guide](https://claude.ai/artifact/TmVdYWQjxCzcka9m1fcn9h). See the [full documentation](https://claude.ai/artifact/D9wJnfjzxCi9a8eeCDcB5n) for the settings glossary, design rationale, guidelines and changelog. Changes are also listed in `CHANGELOG.md`.

A small C++ / DirectX 11 app for showing off characters and animations. You can view and light models, play animations through the scene camera or an orbit camera, and export playblasts or high-quality renders as PNG frames and MP4 video.

Made by Ben (eeb78120@gmail.com).

---

## Run it (no building needed)

1. Unzip anywhere.
2. Double-click **`bin\Stager.exe`**.
   - Windows may show "Windows protected your PC" because the app isn't signed. Click **More info, then Run anyway**.
3. Follow the **Get started** card: import your character FBX (the mesh skinned to its joint hierarchy), import animations onto it, pick a look in **Lights**, then render an MP4 in **Render**. You can also drag an **.fbx** or **.obj** onto the window.

Requirements: Windows 10 or 11 and any DirectX 11 GPU, including Intel HD / UHD integrated graphics. If no GPU is usable, it falls back to software rendering, which is slow but works.

MP4 video is built in: Windows encodes it (Media Foundation), so ffmpeg is no longer needed. On Windows "N" editions, install Microsoft's free *Media Feature Pack* to get MP4.

---

## Exporting from Maya

File > Export Selection > **FBX**, then:
- **Animation:** on, and turn on **Bake Animation** (keeps IK, constraints and Control Rig results)
- **Deformed Models > Skins:** on
- **Cameras:** on (your shot camera then shows up in the Outliner under **Cameras** and in the viewport's **Camera** dropdown)
- **Embed Media:** on (packs textures into the FBX), *or* keep textures in a `textures` or `sourceimages` folder next to the FBX
- Textures should be **PNG / JPG / TGA**. TIFF and EXR aren't read yet. If a `.tif` is referenced, the viewer also looks for a `.png` or `.jpg` with the same name.

Units are converted automatically (Maya cm become metres). Y-up is kept.

---

## Controls

| Viewport | |
|---|---|
| Left drag | orbit |
| Middle drag | pan |
| Right drag / mouse wheel | zoom |
| Shift + left drag | rotate the key light |
| Ctrl + left drag | pull cloth or hair (live physics) |
| Axis widget (top right) | click X / Y / Z to look along that axis |
| F | frame the selection (components, mesh, control, light); nothing selected = everything |
| A | frame everything |
| Hold right mouse | marking menu (Vertex / Edge / Face / Object Mode, tools) - quick right-click = full menu |
| Alt + right-drag | dolly |
| G / J | grid / joints on-off |
| Click | select a mesh, collider or snapshot |
| Q / W / E / R | select / move / rotate / scale gizmo |
| D (hold) | move the pivot (like Maya) |
| X / V (hold) | snap to grid / to a vertex |
| + / - | gizmo size |
| H / Shift+H | hide selected / show everything |
| Del / Esc | delete (snapshot, collider) / deselect |
| Shift+S | snapshot the pose (ZBrush style) |
| B | cycle background (studio backdrop, dark, off-white, navy) |
| S | key the selection (nothing selected: the camera) |
| Shift+W / E / R | key only move / turn / scale |
| , / . | previous / next key |
| F8 / F9 / F10 / F11 | object / vertex / edge / face mode (modeling) |
| B | soft select (in a component mode; B + middle-drag: radius) |
| Ctrl+E | extrude |
| > / < | grow / shrink the selection |
| Drag a vertex / edge / face | move it (component modes; soft select applies) |
| Ctrl+C / Ctrl+V | copy / paste keys (Graph Editor: the selected keys; elsewhere: the selection's keys on this frame) |
| Ctrl+Z / Ctrl+Y | undo / redo (also Ctrl+Shift+Z) |

| Timeline | |
|---|---|
| Space | play / pause |
| Left / Right arrow | step one frame |
| Home / End | first / last frame |
| Ctrl+O / Ctrl+R | open / reload file |

You can drag and dock all panels anywhere. **View > Reset layout** restores the default layout. Hover any setting's name for an explanation. Every colour has an eyedropper button that picks a colour from anywhere on the screen.

---

## Features

- **Realistic mode:** PBR (GGX) with key, fill and rim lights, PCSS soft shadows, a gradient or HDRI sky, and ACES filmic tonemapping.
- **Ray traced mode:** a progressive GPU path tracer (DirectX 11 compute + BVH). It gives soft shadows from light size, real reflections and bounce light.
- **Lights:** add directional, spot and omni lights; HDRI sky.
- **Display:** wireframe, subdivision preview, hide / lock, chromatic aberration.
- **Hair:** realistic anisotropic hair shading with opacity maps, and a procedural stylized hair shader (clumps, shine band, cut tips, colour gradient).
- **Stylized mode:** 2 or 3 tone cel shading, tinted shadows, rim light, toon highlight, and inverted-hull outlines with a constant pixel width.
- **Presets:** Studio, Dramatic, Soft, Anime, Reel. Presets keep your Floor, Clay and Textures switches.
- **Materials (PBR):** base colour, normal (OpenGL or DirectX), packed ORM, roughness, metallic, AO and emissive maps you can load per material, plus clear coat and subsurface.
- **Glass:** transmission, IOR, dispersion and tint (ray traced refraction; bent and tinted in real time).
- **Studio background:** a seamless paper backdrop mesh (floor curving up into a wall) and a mirror ball in a dark room. The backdrop catches real shadows and is left out of framing.
- **Floor:** an endless floor that melts into the background through an atmosphere haze, in any preset. *Match background* keeps its colour as picked, so changing the lights never pulls it away from the background.
- **Undo / redo** for transforms, materials, lights, physics settings, snapshots, colliders and saved cameras (200 steps, a few KB each).
- **Physics:** spring joints for hair, tails and capes (by joint name) and painted cloth (colour set `cloth`: white = simulate, black = pinned), with automatic body colliders and wind. Live: Ctrl+drag to pull cloth, add sphere / capsule colliders and move them (or the character) while it simulates.
- **Groups:** Ctrl+click items of one kind and press Ctrl+G to move and edit them together.
- **Outliner:** character (meshes, skeleton with every joint), animations, cameras (FBX and saved views, look through them), colliders, lights and snapshots, plus an **Add** menu.
- **Objects:** click to select; move/rotate/scale gizmo for the character, single meshes, colliders and snapshots; change any object's material.
- **Snapshots:** Shift+S leaves a frozen copy of the pose to build pose sheets.
- **Import animation:** play another FBX's animation on your skeleton. Joints are retargeted by name and rest pose, so Mixamo, Unreal, Maya HumanIK and most custom naming schemes work on each other.
- **Reel look:** clay override + lit grid floor fading into a navy studio. **Turnaround sheets:** 3-8 views in one PNG.
- **Joints:** Maya-style bones (right red, left blue, centre yellow), X-ray through the mesh, works with joint-only FBX files.
- **Backgrounds:** dark studio, light grey, seamless white, navy, or custom. Grid on/off.
- **Modeling (Maya-style):** vertex / edge / face modes, soft select, move / rotate / scale with tool settings, extrude, bridge, insert edge loop, merge, fill hole, delete, flip, relax, and **Quad Draw** retopology. Right-click a mesh for the modes and tools, or use the Modeling Toolkit.
- **Shelf and toolkit:** a Maya-style icon shelf (Poly / Create / UV / Paint) in the Modeling and Texturing workspaces; the Modeling Toolkit as icon boxes.
- **UV Editor (like Maya's):** select UVs / edges / faces / shells, move / rotate / scale (W E R), cut and sew, unfold, align, layout with padding / tile settings, texel density, a UDIM tile grid, a right-click menu, and a separate Paint mode. UDIM texture sets load as one texture. UV checker preview on the meshes (colour grid or black and white).
- **Texture painting:** Paint, Erase, Blur and Projection (paint an image from the view) brushes, on the mesh or in the UV Editor.
- **Sockets:** Unreal-style named attach points on joints for weapons and props (Rigging > Sockets).
- **Rigging:** bind a mesh to the skeleton, paint skin weights (Replace / Add / Scale / Smooth), flood, prune and mirror weights; curve controls (coloured, parented) with parent / orient / point constraints, IK handles with pole vectors, and a one-click biped **Auto-Rig**. Controls can be keyed and edited in the Graph Editor.
- **Keyframes:** key the camera, lights, the character, meshes and added characters (S, the Timeline's Key button, Auto key), and edit the curves in the **Graph Editor** (move keys, Auto / Spline / Linear / Flat / Stepped tangents, drag tangent handles).
- **Default scene:** the sample character (`bin\\samples\\Jigsaw.fbx`) in clay. *New stage* is one clay ball.
- **Sequencer:** clips sit freely on a character's track: drag to move (snaps to frames and clip edges), drag edges to trim, overlap two to crossfade, drop a clip onto another to swap it, set the track length.
- **Materials:** drag a material ball onto a mesh in the viewport (the part under the mouse; Shift: the whole mesh) or onto a mesh in the Outliner.
- **Motion smear:** paint where it may smear (white smears, black stays put).
- **GPU:** picks the fast GPU on laptops with two GPUs (Look > Performance to change).
- **Animation:** skeletal animation from FBX (GPU skinning, 4 influences per vertex), multiple takes/clips, loop, speed control, frame stepping.
- **Cameras:** a Maya-style orbit camera with a lens in mm, or the animated cameras from your FBX.
- **Turntable:** spins the *model* under fixed lights, like Marmoset. "360 turntable over the range" in the export panel makes a perfect loop.
- **Export:**
  - *Playblast*: fast, uses the viewport settings.
  - *High quality*: 8x MSAA, 4K shadows and 2x supersampling.
  - Output is an MP4 video, a PNG sequence, or both. Rendering steps through exact frames at a fixed rate, so every frame is correct even on a slow PC.
  - *Web viewer* (File > Export web viewer): a single .html page that opens in any browser - orbit, play / scrub the animation, turntable. For portfolio sites, like Marmoset Viewer.

## Performance tips for weaker PCs
- **Look > Performance:** set Anti-aliasing to 2x and Shadow map to 1024.
- Leave **Power saver** on. The viewport stops redrawing when nothing moves.
- Large textures are automatically reduced to 2048 px to save video memory.
- The app always uses vsync, so it never renders faster than your monitor.

---

## How the code works (start here if you're learning C++)

```
src/
  main.cpp      Window, UI panels (Dear ImGui), camera, gizmo, outliner, undo, snapshots, timeline, export
  VideoWriter.* MP4 (H.264) output through Windows Media Foundation
  Physics.*     Spring joints + painted cloth (position-based dynamics), auto colliders
  Scene.h/.cpp  Loads FBX/OBJ with ufbx -> meshes, materials, textures, cameras.
                Bakes each animation clip into a per-frame cache of world matrices.
  RayTrace.cpp  Ray traced mode: CPU skinning -> BVH (Bvh.h) -> compute-shader path tracer
  Renderer.*    DirectX 11: shadow pass -> background -> characters -> outlines
                -> ground shadow -> grid, into an offscreen texture shown by ImGui
  Shaders.h     All HLSL shaders (PBR, toon, outline, shadow, grid, ground, background)
  Math.h        Tiny vector/matrix library (right-handed, Y-up, like Maya)
assets/         make_logo.py (logo, stage.ico) and make_icons.py (toolbar icons -> src/IconData.h)
third_party/    Dear ImGui (docking), ImGuizmo, ufbx, stb_image (all MIT / public domain)
```

Each frame works like this:
1. Build the UI.
2. Read the bone matrices for the current time from the baked cache.
3. Upload them to the GPU.
4. Render the shadow map, then the scene, into the viewport texture.
5. Draw the UI on top.

Skinning runs in the vertex shader (`Skin()` in Shaders.h): `world = sum(weight * boneWorld * inverseBind) * vertex`. It's the same maths as Maya's skinCluster.

**Good first changes to try:**
1. Add a 4th light: copy `rim` in `RenderSettings` and add it to the shader.
2. Change the toon ramp in `PSMain`.
3. Add a new preset in `applyPreset()` / `kPresetNames`.

---

## Build from source

**Option A, Visual Studio (recommended):**
1. Install *Visual Studio Community* with **Desktop development with C++**.
2. Double-click **`build.bat`**. It writes `bin\Stager.exe`.
3. Or open the folder in Visual Studio (File > Open > Folder). It detects `CMakeLists.txt`, and you can then press F5 to run with the debugger.

**Option B, any CMake + compiler:**
```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

No downloads are needed. All libraries are in `third_party/`.

---

## Not in this version yet (good next steps)
- A denoiser for ray traced mode (it currently just takes more samples)
- Blendshapes (FACS) playback
- HDRI image-based lighting (`.hdr` files)
- SSAO, bloom, depth of field
- Proper hair shading (subsurface is a fast approximation for now)
- Saving and loading look settings and scenes
