Prefer not to leave comments in the code. Put comments in the commit messages.
Documenting sections that are unclear from the code itself is acceptable - follow linux kernel regarding comment rules. Comment why, not restate the code.

Whenever you change the code, do not break existing API - the plugin API is the most important one that cannot change.

For linux to build, use `linux/build` cmake. Note that on linux we are using `dows` to compile Windows code - `DOWS` define is always enabled.

Modern C++17 is allowed. Prefer it to WinAPI for cross platform code.
