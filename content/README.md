# Bundled content

This folder contains replacement assets for everything the engine loads
from `rbxasset://` at startup: surface textures, sky images, stock
sounds, fonts, cursors, character and projectile models, the safe chat
menu, the profanity word list, and the LDraw colour/part map.

All of it is generated procedurally by `tools/generate_content.py`
(run `python3 tools/generate_content.py` to regenerate, or with
`--check` to validate). No files were copied from a Roblox client.
The generated files are dedicated to the public domain (CC0 1.0);
the generator script itself is part of OpenRBX and is released under
the GPLv3 like the rest of the source.

The build copies this folder next to the `Roblox` client and the
`WebService` binary as `content/`, and the engine finds it there
automatically, so no manual copying is needed to boot the game.

To override any bundled file, put your own copy in the user content
folder instead (`%COMMON_APPDATA%\Roblox\content` on Windows,
`$XDG_DATA_HOME/Roblox/content` or `~/.local/share/Roblox/content`
on Linux), or set the `OPENRBX_CONTENT_DIR` environment variable to a
folder with the same layout. The user folder is only used when no
bundled `content/` folder sits next to the executable.
