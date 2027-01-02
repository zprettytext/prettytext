#pragma once

// Task ids passed on the command line when a taskbar jump list item is chosen.
// main.cpp routes them to the matching menu command of the running instance.
constexpr wchar_t kTaskExit[] = L"exit";

// Adds the tasks shown when the taskbar button is right-clicked. Failures are
// logged and leave the app fully usable without a jump list.
bool InstallTaskbarJumpList();
