#pragma once

// A task with a large stack in PSRAM for running Lua (the device only). The
// interpreter recurses on the C stack (calls through pcall, metamethods, the
// parser), more than the main task's 16 KB allow; with its own 48 KB stack a
// deep script ends in "C stack overflow", never in a crash.
//
// Run(fn) runs fn there and waits; meanwhile OnMain(fn) from the Lua task
// hands work back to the waiting main task (a panel refresh, which takes the
// panel lock and holds off flash writes). Nothing else runs Lua, so there is
// no locking around the interpreter.

#include <functional>

namespace lua_task {

/** Run `fn` on the Lua task and wait for it (directly, if called from the Lua task). */
void Run(const std::function<void()>& fn);
/** From the Lua task: run `fn` on the task waiting in Run, and wait. Elsewhere: run it here. */
void OnMain(const std::function<void()>& fn);
/** A moment for the other tasks (a long callback). */
void Yield();

} // namespace lua_task
