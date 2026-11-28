#pragma once
// Studio set dressing: backdrop and reference balls.

void setMirrorBall(App& app, bool on);
bool mirrorBallShown(const App& app);
void syncStudio(App& app);
void addCharacter(App& app, const std::string& p);
void importAnimationForDialog(App& app, int k);
void importFile(App& app, const std::string& p);
void importDialog(App& app);
void importAskPopup(App& app);
