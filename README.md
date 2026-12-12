# Compositor Agent

Run reproducible photo edits from JSON, Python CLI or a local MCP client. The renderer runs without an editor window. Start with a small RAW draft and replay the recipe on the original for export. Use a fresh output folder for each job.

| Platform | Status | Entry point |
| --- | --- | --- |
| macOS on Apple silicon | Tested native engine, Agent 2.0 | [Build and run](Agent/README.md) |
| Windows x64 | Native C++20 console backend | [Build, package and limitations](docs/windows.md) |

## Quick check on Mac

```sh
Agent/build.sh
Agent/cli.py doctor
python3 Agent/test.py
```

[Recipe fields](Agent/schema.json) · [Example](Agent/example.json) · [MCP server](Agent/server.py) · [Project format](docs/project-format.md)

Jobs use the permissions of the calling account. Run trusted recipes locally. Keep originals, private paths, generated results and local credentials out of commits.

## Origin

Independent project based on [Compositor 1.5.3](https://github.com/robbietilton/Compositor/tree/554104cf1c2de844c1acbd60b4f7b422bd6ce7bd) by Robbie Tilton / Wonder Assembly LLC. This snapshot takes Agent, the required Compositor source tree, project format notes and MIT license from the [headless prototype](https://github.com/Asterracy/Compositor/tree/1c9c224d60dacfbbf5c81451832416bd70d48493). The upstream desktop distribution and release workflows are separate. See [LICENSE](LICENSE).
