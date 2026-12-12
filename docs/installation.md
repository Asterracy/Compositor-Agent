# Install Compositor Agent

The [v2.0.0-beta.1 prerelease](https://github.com/Asterracy/Compositor-Agent/releases/tag/v2.0.0-beta.1) contains self-contained CLI archives. Select Apple silicon running macOS 26 or newer, or 64-bit Windows on x64. Use native shells. An Intel Mac, Rosetta shell or Windows ARM installation is outside the tested targets. No administrator privileges, GUI editor or system Python required.

## Let an agent install it

Give your agent the [repository](https://github.com/Asterracy/Compositor-Agent) and ask it to install the CLI. Agents should read [AGENTS.md](../AGENTS.md), use the tagged installer and check the asset hashes. Never execute remote text straight from a pipe. Only add a skill, an MCP connection or shell profile changes when specifically requested.

## Per-user scripts

Download SHA256SUMS and the appropriate script from the same release into an empty folder. Inspect the script and compare its SHA-256 with SHA256SUMS first. The installer fetches the archive over HTTPS, verifies the hash, checks the packaged inventory, renders a test and installs in its own version directory. Checksums protect against corruption. Trust in the publisher depends on the GitHub repository. If your system blocks execution, respect the policy and use the source build below. No Developer ID notarization or Authenticode distribution signature is provided for this beta.

**Mac** in Terminal

```sh
shasum -a 256 install.sh
bash install.sh install
C="$HOME/.local/share/compositor-agent/2.0.0-beta.1/compositor"
"$C" doctor
"$C" capabilities
```

**Windows** in 64-bit PowerShell 7

```powershell
Get-FileHash -Algorithm SHA256 -LiteralPath .\install.ps1
.\install.ps1 -Action Install
$C = Join-Path $env:LOCALAPPDATA 'Compositor-Agent\2.0.0-beta.1\compositor.exe'
& $C doctor
& $C capabilities
```

If Python is already installed the source CLI remains available as `python cli.py` inside a portable package. Use the bundled executable by default. To install offline put the platform archive next to SHA256SUMS. Run `bash install.sh install .` or `.\install.ps1 -Action Install -From .`. Set COMPOSITOR_HOME to an absolute, dedicated user directory to change the installation root. Keep that value for verify and uninstall. Do not store edits under that directory.

## Portable mode

Calculate the archive digest with `shasum -a 256` or `Get-FileHash`. Compare to SHA256SUMS from the same tag. Extract the Mac .tar.gz with `tar -xzf ARCHIVE -C NEW_EMPTY_FOLDER` or the Windows ZIP with `Expand-Archive -LiteralPath ARCHIVE -DestinationPath NEW_EMPTY_FOLDER`. Keep every file together. Run the executable at the archive root with `verify` and `doctor`. The internal Python files support only this CLI. No PATH edits are required.

## Upgrade, roll back and uninstall

Install each release alongside the previous one. Run the new executable's doctor and try a copied recipe with a new output folder. Select its absolute path in your agent. Roll back by switching to the earlier version's path. Project files can change between releases, so keep a compatible copy. There is no automatic update.

Use the script **from the installed version** and the original root. Run `bash install.sh verify` or `.\install.ps1 -Action Verify`. Replace verify with uninstall to remove only the matching verified version. If a file was added or changed, inspect the folder and move personal files elsewhere before manually removing the installation. For portable mode remove the dedicated extracted directory after checking its contents. Remove optional skill directories and client registrations separately.

Handled failures clean staging. After a hard kill, check for active installers before removing a stale version lock or inspecting .staging.* under the dedicated root. Inspect .compositor-* beside a requested output before cleanup. Never use a previous output or original as a new destination.

## From source

Check out tag v2.0.0-beta.1. macOS requires the macOS 26 SDK, Swift 6.2+ and Apple silicon. Use `bash Agent/build.sh` then `python3 Agent/cli.py doctor`. For Windows follow the [MSVC instructions](windows.md). Source CLI users need Python 3.9+ on Mac or 3.12 on Windows. The optional MCP adapter needs its own Python environment. For the precise portable build see the [workflow](../.github/workflows/windows.yml). It installs pinned build tools before test-only dependencies. The Windows intermediate package in docs/windows.md is for developers.
