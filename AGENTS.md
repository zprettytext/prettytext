# AGENTS.md

## Project Guidelines

### Naming Conventions

- Both **camelCase/PascalCase** and **snake_case** naming styles are allowed.
- Follow the naming convention already used in the current file.
- When modifying existing code, preserve the surrounding naming style unless there is a strong reason to change it.
- Do not introduce a different naming style into an existing file unnecessarily.

### Comments

- Write comments in **English**.
- Avoid comments unless they provide meaningful value.
- Keep comments **short and concise** when they are necessary.
- Prefer clear code and descriptive names over explanatory comments.
- Do not add comments that merely restate what the code does.

### Source Encoding

- All C/C++ sources are **UTF-8 with BOM** and every project compiles with `/utf-8`.
- Write Chinese (or any other non-ASCII) text directly in comments and string literals; do not hand-write `\uXXXX` escapes for readability (`L"\u7ec8\u7aef"` is only legacy).
- Never save a source file as GBK/ANSI. If a tool mangles UTF-8, fix the tool, not the file.
- `.rc` / `.rc2` files are read by `rc.exe` with the ANSI code page: keep them ASCII, or UTF-16 with BOM.
- `3rdparty/` is not converted; do not change the encoding of files there.

### Windows Desktop Application

- This is a **Windows desktop application**.
- Prefer Windows-native APIs and existing project abstractions when appropriate.
- Follow the existing project's architecture, patterns, and conventions before introducing new abstractions or dependencies.
- Be mindful of Windows-specific concerns such as Unicode, path handling, process/thread behavior, handles, COM, and resource lifetime.

### Error Handling and Logging

- Handle failures explicitly; never silently ignore a failed operation.
- Record errors through the project logging API: use `LOG(ERROR)` (and `LOG(WARNING)` for recoverable cases). `LOG` comes from `chromium/base/logging.h` and is already available via `stdafx.h` → `thirdparty/chromebase.h`.
- Do not use `std::cerr` / `std::wcerr`, `printf`, or `OutputDebugString` for diagnostics when `LOG(...)` is available.
- Include enough context to diagnose the failure: the operation, the error code (e.g. `GetLastError()`), and the affected path or value.
- Keep an existing user-facing `MessageBox` where one already exists; the log entry complements it, it does not replace it.

### Build and Verification

- **Do not perform compilation or build verification by default.**
- The project has a relatively complex Windows build environment, so skip compilation/testing steps unless explicitly requested.
- When making code changes, perform static reasoning and carefully check for obvious syntax, type, lifetime, and integration issues.
- Do not claim that the code has been compiled or tested unless this was explicitly performed.

### General Development Practices

- Make the smallest change necessary to fulfill the request.
- Reuse existing utilities, helpers, and abstractions when possible.
- Avoid unnecessary refactoring or unrelated changes.
- Preserve existing behavior unless the requested change requires otherwise.
- Follow the existing code style and architecture of the project.
- Consider ownership, lifetime, thread safety, and error handling when working with C++ resources.

### UI Framework

- The UI is built on a modified fork of Cycfi Elements, **not** upstream Elements. Do not apply upstream docs (Artist canvas, `view.content()`, limits-based layout) to this codebase.
- `element` derives from `FlexBoxNode`: every control owns a `YGNode`, and layout is a single `YGNodeCalculateLayout` pass over the element tree. Size and position go through flex properties, never manual coordinates.
- `view` owns an ordered `_layers` list; `main_layer()` is `_layers[0]`. Overlay layers each have their own native canvas.
- Trigger repaints with `view::refresh(...)`, never call `draw` directly; call `view::layout(...)` or `layout_all(...)` after changing layout properties.
- Marshal cross-thread UI updates through `TaskManager::PostUITask`.
- Entry point for the main window is `PrettyTextContainer` (`projects/PrettyText/PrettyTextContainer.h`). Full architecture: `docs/ui-framework.md`.

### File Search
Use `rg` (ripgrep) for file discovery and searching file contents.
* Use `rg --files` to search for files.
* Use `rg "<pattern>" <path>` to search file contents.
* Prefer `rg` over `find`, `grep`, or other file-search tools when possible.
