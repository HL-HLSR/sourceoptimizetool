# Contributing

Thanks for wanting to help.

## Before you start

- For anything that changes engine patches, hooks or what is written into the game's memory, open an issue first and describe the change.
- Small fixes can go straight to a pull request.

## Rules

- Commit messages in English: `area: what was done`.
- One change per pull request.
- A change to patching or hooking code comes with a test in `tests/`. Run `build.cmd test` on Windows; `build_linux.sh` runs the pure tests on Linux.
- Never widen what the plugin patches without a check of the engine bytes: on an unknown engine the plugin must do nothing.
- Do not commit build output (`out/`, `.dll`, `.so`, `.pdb`).

## License

By contributing you agree that your code is released under the [MIT License](LICENSE) of this repository.

How to build: [README.md](README.md#%EF%B8%8Fbuilding).
