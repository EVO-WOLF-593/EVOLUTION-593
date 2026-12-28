#pragma once
// optiscaler-renegado: if the game didn't start with frame generation on, it stays off until the user says so
namespace RenSafeStart
{
// Once, at startup, with the frame generation input of the ini. True: generation must stay off this time
bool Check(bool fgConfigured);
bool Blocked();
// Frame generation is about to make its swapchain: from here on an unfinished start counts. Not at startup: launchers
// (Ubisoft Connect) start the game, close it at once and start it again
void Arm();
void OnFrame(bool fgActive);
void OnExit();
// The user changed the settings or asked to try again
void Clear();
} // namespace RenSafeStart
