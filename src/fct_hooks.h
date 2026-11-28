#pragma once

namespace TriuneFCT3D {

bool InstallHooks();

// True when every installed hook site still holds exactly the bytes we wrote
// (nobody patched over us), so restoring the originals and freeing the DLL is safe.
bool HooksStillOurs();

// Restores every site that still holds our patch. Returns false if any site was
// patched over by another module: that hook is left in place in pass-through mode
// and its trampoline is kept, so the caller must NOT free the DLL.
bool UninstallHooks();

} // namespace TriuneFCT3D
