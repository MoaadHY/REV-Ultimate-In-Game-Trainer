# Building from source

You need Windows, Visual Studio with the C++ x86 tools ("Desktop development with C++"), and CMake (included with Visual Studio). Everything else is in this repository.

Open "Developer PowerShell for VS" from the Start menu, go to this folder, and run:

```
cmake -B build -A Win32
cmake --build build --config Release
```

The result is `build\Release\RERevUltimateTrainer.asi`.

An `.asi` file is a normal 32-bit DLL that Ultimate ASI Loader loads into the game.

## Libraries
[Dear ImGui](https://github.com/ocornut/imgui) by Omar Cornut (MIT) draws the menu. [MinHook](https://github.com/TsudaKageyu/minhook) by Tsuda Kageyu (BSD 2-Clause) hooks the game's functions. Both are in `vendor` with their licences.

Fan-made. Not affiliated with or endorsed by Capcom.
