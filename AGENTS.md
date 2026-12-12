# Compositor Agent

## Installing for an end user

For a request to install this tool, start with the tagged [installation guide](docs/installation.md). Do not compile or modify the checkout by default.

1. Detect the native OS and architecture. Support Apple silicon macOS 26+ and Windows x64. Identify the release as `v2.0.0-beta.1`. Use the exact assets at https://github.com/Asterracy/Compositor-Agent/releases/tag/v2.0.0-beta.1 (a prerelease, so do not use releases/latest). Never choose an editor app or an Actions artifact.
2. Check for an existing verified installation. Default to CLI only. Download the matching script, SHA256SUMS and examples ZIP to a new temporary directory over HTTPS. Verify the script and ZIP hashes, inspect the script and run it under normal OS policy. Stop on hash mismatch. Never change OS protections or register global tools without the user's choice. If blocked, explain the source build option.
3. Run the versioned executable with doctor and capabilities. From a writable working directory outside the installation, extract the verified examples and run `run examples/first-edit.json NEW_DIR`. Check JSON success, result.png at 640 × 400, result.comp, recipe.json and report.json. Use a new name on every attempt. Return the actual executable and preview paths.
4. For photos use [the skill](skills/compositor-agent/SKILL.md). Never upload them. Obtain user consent before letting an external model see a preview. Only if requested, follow [the setup guide](docs/agents.md) for a project skill or an explicit MCP client entry.

## Development

Read README.md, Agent/README.md and Agent/schema.json. For Windows use docs/windows.md. The original scope in docs/windows-headless.md records the pre-integration milestone. For releases use docs/release.md. Keep the public JSON recipe stable. Preserve the Mac backend and never silently ignore an unsupported option. Use synthetic test data. Do not publish private files, secrets, local paths or real user images. Write changes only in this project. Keep upstream licenses and record dependency revisions. Test the actual engine where available, and distinguish results on each OS from tests still awaiting runners. Keep source and developer documentation in English. Pair user-facing English and Simplified Chinese onboarding.
