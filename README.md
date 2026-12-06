<p align="center"><img src="assets/logo_256.png" width="160" alt="Stager logo"></p>

# Stager

![Stager: a character lit and posed in the viewport, with the Outliner, Timeline, Graph Editor and Render panel](docs/screenshot.jpg)

A previz and presentation tool for 3D characters and animation, for Windows. Bring in a character from Maya or Blender, light it, block shots with keyed cameras and camera cuts, rig and adjust the animation, and render stills, turntables and MP4 video in real time or with a GPU path tracer. It is built to stay responsive on modest hardware (integrated GPUs and laptop RTX cards).

Written in C++17 on DirectX 11 with Dear ImGui.

---

## Install

Download **StagerSetup.exe** from [Releases](../../releases) and run it. It installs to Program Files and adds a Start menu entry, an optional desktop shortcut and an uninstaller.

- Windows may show "Windows protected your PC" because the installer isn't code-signed: click **More info → Run anyway**.
- Requirements: 64-bit Windows 10 or 11 and a DirectX 11 GPU (Intel UHD / Iris Xe and up).
- Settings and layouts are stored in `%LOCALAPPDATA%\Stager`, renders go to `Documents\Stager\Renders` by default.

Stager opens on an empty stage. Drag an **.fbx** / **.obj** onto the window (or **File > New from preset** for the sample character, an animation stage or a still life), pick a look under **Stage > Lighting & sky**, then render with the toolbar's render buttons (settings under **Stage > Render**).

---

## Exporting from Maya

File > Export Selection > **FBX**, then:
- **Animation:** on, and turn on **Bake Animation** (keeps IK, constraints and Control Rig results)
- **Deformed Models > Skins:** on
- **Cameras:** on (your shot camera then shows up in the Scene panel under **Cameras** and in the viewport's **Camera** dropdown)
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

The layout follows Marmoset Toolbag: workspace tabs (Stage, Model, Texture, Rig, Animate) next to the menus; the **Scene** panel on the left holds the tree and, under it, the **Properties** of whatever is selected; the **Stage** rows at the top of the tree (Render, Lighting & sky, Viewport, Physics) show the scene-wide settings there; materials are on the right. Panels can be dragged and docked anywhere; **Window > Reset layout** restores the default. F1 lists the keyboard shortcuts. Hover any setting's name for an explanation. Every colour has an eyedropper button that picks a colour from anywhere on the screen.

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
- **Scene panel:** Stage settings, character (meshes, skeleton with every joint), animations, cameras (FBX and saved views, look through them), colliders, lights and snapshots, plus an **Add** menu.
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
- **Materials:** drag a material ball onto a mesh in the viewport (the part under the mouse; Shift: the whole mesh) or onto a mesh in the Scene panel.
- **Motion smear:** paint where it may smear (white smears, black stays put).
- **GPU:** picks the fast GPU on laptops with two GPUs (Stage > Viewport > Performance to change).
- **Animation:** skeletal animation from FBX (GPU skinning, 4 influences per vertex), multiple takes/clips, loop, speed control, frame stepping.
- **Cameras:** a Maya-style orbit camera with a lens in mm, or the animated cameras from your FBX.
- **Turntable:** spins the *model* under fixed lights, like Marmoset. "360 turntable over the range" in the export panel makes a perfect loop.
- **Export:**
  - *Playblast*: fast, uses the viewport settings.
  - *High quality*: 8x MSAA, 4K shadows and 2x supersampling.
  - Output is an MP4 video, a PNG sequence, or both. Rendering steps through exact frames at a fixed rate, so every frame is correct even on a slow PC.
  - *Web viewer* (File > Export web viewer): a single .html page that opens in any browser - orbit, play / scrub the animation, turntable. For portfolio sites, like Marmoset Viewer.

## Performance tips for weaker PCs
- **Stage > Viewport > Performance:** set Anti-aliasing to 2x and Shadow map to 1024.
- Leave **Power saver** on. The viewport stops redrawing when nothing moves.
- Large textures are automatically reduced to 2048 px to save video memory.
- The app always uses vsync, so it never renders faster than your monitor.

---

## How the code is organised

```
src/
  main.cpp        Entry point: window, message loop, frame pacing
  StagerApp.h     Shared header: libraries + every module's types and functions
  app/            Application logic: state, camera, per-frame pose evaluation, keyframe channels,
                  picking, undo, render jobs, scene objects
  ui/             Panels and tools (Dear ImGui): viewport, outliner, timeline, graph editor, sequencer,
                  modeling, UV editor, rigging, rig builder, materials, lighting, physics
  io/             Scene files and stages, FBX animation export, web viewer export, MP4 (Media
                  Foundation), embedded resources
  render/         DirectX 11 renderer, HLSL shaders, compute-shader path tracer + BVH
  scene/          FBX / OBJ loading (ufbx), animation baking, polygon editing, primitives,
                  physics (springs, cloth, ragdoll), math
  app.rc          Embeds the icon, manifest, UI icon atlas, logo and web viewer template (from assets/)
assets/           Icons, logo, web viewer template; make_icons.py / make_logo.py regenerate them
installer/        Windows installer script (NSIS)
third_party/      Dear ImGui (docking), ImGuizmo, ufbx, stb_image (all MIT / public domain)
```

Each frame works like this:
1. Build the UI.
2. Read the bone matrices for the current time from the baked cache.
3. Upload them to the GPU.
4. Render the shadow map, then the scene, into the viewport texture.
5. Draw the UI on top.

Skinning runs in the vertex shader (`Skin()` in Shaders.h): `world = sum(weight * boneWorld * inverseBind) * vertex`. It's the same maths as Maya's skinCluster.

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

No downloads are needed: all libraries are in `third_party/`. A build run from `bin\` is portable (it keeps its settings next to the exe because of `bin\Stager.portable`).

**Installer:** with [NSIS](https://nsis.sourceforge.io) installed, run `makensis installer\Stager.nsi` after building; it writes `installer\StagerSetup.exe`.

---

## Roadmap
- Denoiser for the path tracer
- Destruction (pre-fractured rigid bodies)
- Blendshape (FACS) playback
- Sockets and camera cuts in FBX export

---

## License

MIT, see `LICENSE`. Third-party libraries in `third_party/` keep their own licenses (MIT / public domain).
