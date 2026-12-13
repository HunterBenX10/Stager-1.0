#pragma once
// UV Editor and UV toolkit.

struct UVLayoutOpts { float shellPad = 0.01f, tilePad = 0.005f; bool rotate = true, equalDensity = true; int tileU = 0, tileV = 0; int arrange = 0; };

void uvShelfOp(App& app, int op);
void uvEditorWindow(App& app);
