
Rayx is written in C++.

# Debugging the application's C++
If you are using VS Code, you may create a new Debugging Setting to launch rayx through gdb. [More here](https://code.visualstudio.com/Docs/editor/debugging)

Once the setting file (launch.json) is ready, you can change and add arguments for VSCode/gdb to parse. 
- set "program" : "${workspaceFolder}/build/bin/TerminalApp" (For TerminalApp)
- set "args" : [arg1,arg2 etc.] (keep arguments between " " )
- set "cwd" : "${workspaceFolder}/build/bin/"

If you are familiar with gdb, add more commands in setupCommands, eg. Disassembly Flavor for Intel 
