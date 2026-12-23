# CbprojEditor
An editor for cbproj structures, without the C++Builder's annoying quirks

## Version
The base version (`major.minor.patch`) is in `Version.txt`. Before each build
`Tools/GenerateVersion.ps1` writes `Version.h` and `Version.doxyfile` from it
and from git: the fourth field is the number of commits, and the file
description of `CbprojEditor.exe` names the branch, the commit and an unclean
working tree. A Release build also writes `CbprojEditor.version.json` next to
the executable.

## Documentation
The project **Docs** (`Doc/Docs.vcxproj`, in the solution's *Tools* folder) is
built on request only: right click → Build. It generates the developer
documentation into `Bin/Docs/html` from `Doc/CbprojEditor.dox`. It needs
[Doxygen](https://www.doxygen.nl) and, for the graphs,
[Graphviz](https://graphviz.org), both on the PATH.

## Release
The project **Release** (`Release/Release.vcxproj`) is built on request only
as well, and **building it publishes**: it builds CbprojEditor in Release for
x64, packs `CbprojEditor.Version.<version>.x64.zip` into `Bin/Release`, creates
the tag `Version<version>` on the built commit and the GitHub release with
`Release/ReleaseNotes.md` as its text.

1. Write `Release/ReleaseNotes.md`, commit and push.
2. Build the project **Release**.

A dirty tree, a commit that is not on GitHub yet or an existing tag stops it.
It needs the [GitHub CLI](https://cli.github.com), signed in with
`gh auth login`. `msbuild Release\Release.vcxproj -p:Platform=x64 -p:ReleaseDraft=true`
creates a draft.
