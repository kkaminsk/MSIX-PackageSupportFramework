# CLAUDE.md

This file guides Claude Code (claude.ai/code) when working in this repository. It is local only (git-ignored), as is `openspec/`.

## What this is

The MSIX Package Support Framework (PSF): native C++ runtime fixes ("fixups") that let classic Win32 desktop apps run inside an MSIX package. It uses Microsoft Detours (vendored in `Detours/`) to hook Win32 APIs at runtime. Windows only.

## Build

From an **admin Visual Studio Developer Command Prompt** at the repo root:

```
buildall.cmd
```

This builds `CentennialFixups.sln` and `tests/tests.sln` for x86/x64 × Debug/Release. To build one variant:

```
msbuild CentennialFixups.sln /p:platform=x64;configuration=debug
msbuild tests\tests.sln     /p:platform=x64;configuration=debug
```

- Output goes to `$(SolutionDir)$(Platform)\$(Configuration)\` (see `Common.props`).
- C++17, warning level 4, **warnings are errors** (`Common.Build.props`). The toolset is v141/v142, so newer Visual Studio may need the toolset retargeted or the older build tools installed.
- Every binary is built in 32-bit and 64-bit forms with a `32`/`64` suffix (`PsfLauncher64.exe`, `FileRedirectionFixup32.dll`, …). Keep that convention: the runtime depends on it.

## Test

Tests can't run as plain unit tests. Each scenario is packed into a signed appx, installed and then launched, because the MSIX restrictions (install-folder ACLs, VFS) apply only to installed packages.

From an **admin PowerShell** (with `makeappx.exe` and `signtool.exe` on PATH, e.g. started from a VS dev prompt), after `buildall.cmd`:

```
cd tests
.\RunTests.ps1
```

`RunTests.ps1` packs every `tests/scenarios/*` folder that has a `FileMapping.txt`, signs it with the test cert in `tests/scenarios/signing/`, installs it, runs `TestRunner.exe`, then removes the packages. The failure count is the exit code. To debug a single scenario, see `tests/README.md` and `tests/scenarios/MakeAppx.ps1`.

Each scenario's `AppxManifest.xml` has an **un-fixed** entry point, which is expected to fail, and a **fixed** entry point, which runs through PsfLauncher and is expected to pass. A new test should check both.

## Architecture

The repo has three runtime pieces:

- **`PsfLauncher/`**: the package's entry-point exe in `AppxManifest.xml`. It reads `config.json`, starts the target exe (plus optional start/end PowerShell scripts) and injects `PsfRuntimeXX.dll`.
- **`PsfRuntime/`**: injected into every process. It detours `CreateProcess` so child processes also get injected, parses `config.json`, and loads the fixups whose `executable` regex matches the current process. It also exports the "PSF Framework" API (`PSFRegister`, `PSFQueryCurrentDllConfig`, package-root and app-id queries). The API surface is in `include/psf_runtime.h` and `include/psf_config.h`.
- **`PsfRunDll/`**: helper for cross-bitness launches (a 32-bit parent starting a 64-bit child, or the reverse).

The fixups live in `fixups/`: `FileRedirectionFixup`, `RegLegacyFixups`, `DynamicLibraryFixup`, `EnvVarFixup` and `ElectronFixup`. Test-only fixups (`TraceFixup`, `WaitForDebuggerFixup`) are in `tests/fixups/`. `PsfShimMonitor/` is a monitoring UI for trace output.

### Fixup contract

These rules come from `Authoring.md` and `PsfRuntime/readme.md`:

- A fixup DLL must export exactly `PSFInitialize` and `PSFUninitialize` (`int __stdcall() noexcept`). The names must not be mangled. That is easy to get wrong in 32-bit builds, so use `#define PSF_DEFINE_EXPORTS` before `#include <psf_framework.h>` in **one** translation unit.
- Hook functions with `DECLARE_FIXUP(impl, fixup)` or `DECLARE_STRING_FIXUP` (for A/W pairs through `fixups::detoured_string_function`). `psf::attach_all` and `psf::detach_all` register them inside the Detours transaction that `PSFInitialize` runs in. `PSFRegister` fails if it is called at any other time.
- Fixup configuration sits beside the fixup's entry in `config.json` and is read with `PSFQueryCurrentDllConfig()`. The `as_*` accessors throw on a type mismatch.
- Guard hooked code against re-entrancy (`include/reentrancy_guard.h`): a fixup that calls Win32 APIs can recurse into its own hooks.
- The runtime needs package identity. Outside an installed package, `PsfRuntime` fails to load.

### Shared headers

The shared headers are in `include/`: the PSF framework, Detours, vendored `rapidjson/` and vendored WIL (`wil/`). Don't edit the vendored third-party code (`Detours/`, `include/rapidjson`, `include/wil`) unless the task requires it.

### Other

- `xmlToJsonConverter/`: turns `config.xml` into `config.json` (XSL plus `msxsl.exe`). The runtime reads JSON.
- `*/Metadata.xml` per component: version and when-to-use, validated against `MetadataSchema.xsd`.
- `layout.md`: the files that must sit at the package root (`PsfRuntimeXX.dll`, `PsfRunDllXX.exe`, `config.json`).
- `azure-pipelines/`: the official signed NuGet build. Built locally, the binaries have no telemetry or signing.

## Conventions

- Branches: base all work on `main`. Make topic branches from `upstream/main` and open PRs against `main`. Ignore `develop`, which went stale in March 2024, and the README's `master`/`develop` guidance, which is out of date. Remotes: `origin` = fork kkaminsk/MSIX-PackageSupportFramework, `upstream` = microsoft.
- New files carry the MIT copyright header from `README.md`.
- Run `buildall.cmd` and `tests\RunTests.ps1` before proposing a change as done.
