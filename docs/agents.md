# Connect an agent

The default integration is a single executable. Start with the [installer](installation.md). Keep the user's current workspace separate from the install folder. Record the exact executable path. A CLI-only setup needs no MCP server or skill installation. Tools can call the executable directly with argument arrays, a UTF-8 JSON object on stdin and a fresh output name.

## Install the optional skill

Download the **skill.zip** asset (the filename ends in `-skill.zip`) from the [beta release](https://github.com/Asterracy/Compositor-Agent/releases/tag/v2.0.0-beta.1) and verify its SHA-256. Extract into an empty temporary folder. It contains one directory named compositor-agent. The same files live in [skills/compositor-agent](../skills/compositor-agent). Copy the whole directory including references, using one of these destinations only when requested.

| Client | Project only | Per user |
| --- | --- | --- |
| Codex | `.agents/skills/compositor-agent/` | `~/.agents/skills/compositor-agent/` |
| Claude Code | `.claude/skills/compositor-agent/` | `~/.claude/skills/compositor-agent/` |

Do not overwrite an existing skill. Start a new client session if needed. In Codex mention `$compositor-agent`. In Claude Code use `/compositor-agent`. Tell the agent where you installed the executable if you used a custom path. Try “Inspect photo.jpg, compare a subtle shadow lift with the original and save a full-size JPEG in a new directory.” Review before supplying photos to a remote model.

## Optional MCP over stdio

Use Python 3.12 in a separate virtual environment, or [uv](https://docs.astral.sh/uv/). With uv the server script declares its direct dependency. First start downloads dependencies. Use absolute paths and an existing dedicated project directory. Never set the workspace to the filesystem root or your home directory.

```sh
uv run --script "/absolute/install/server.py" "/absolute/photo-project"
```

This is a stdio server. A terminal waiting for input is normal. For an offline environment first run `python -m venv .compositor-mcp` **outside** the installation, then use that environment's Python to run `-m pip install mcp==1.30.0`. In your MCP client, set command to that Python executable and args to the two absolute paths above. On Windows use Scripts/python.exe from the environment. Use the virtual environment for offline launches.

### Codex

When the user wants a persistent registration, a Codex CLI example is

```sh
codex mcp add compositor -- uv run --script "/absolute/install/server.py" "/absolute/photo-project"
```

Use `codex mcp remove compositor` to remove that entry. Prefer explicit client-scoped settings on shared machines.

### Claude Code

```sh
claude mcp add --transport stdio --scope local compositor -- uv run --script "/absolute/install/server.py" "/absolute/photo-project"
```

Use `claude mcp remove --scope local compositor` to remove this local connection. For clients using JSON, adapt both paths below. Use forward slashes for absolute Windows paths such as C:/Photos/Project.

```json
{"mcpServers":{"compositor":{"command":"uv","args":["run","--script","/absolute/install/server.py","/absolute/photo-project"]}}}
```

## Tool contract

| Method | Parameters | Result |
| --- | --- | --- |
| recipe_reference | optional section, default schema | Full reference, a section such as camera, or capabilities |
| inspect_document | path, optional layers_only | Dimensions, layers, stats or just project metadata |
| edit_document | recipe, output, mode, optional inputs | JSON plus a preview or comparison image when at most 4 MB |

The adapter accepts preview, run, proxy, variants, proxy-variants, batch and proxy-batch. Supply a nonempty list of project-relative file names in `inputs` for batch modes and omit input and canvas in that recipe. Use a relative project path for each input, mask, profile, placement and output. Use the CLI for validation. Check the local capabilities and schema before using [photo tools](photo.md) from a development build. Client image handling is a privacy boundary. The renderer works locally but previews, file names and report paths can go to a model through the client. Use only trusted clients, workspaces and recipes.

Example edit_document arguments

```json
{"mode":"preview","output":"review-01","recipe":{"input":"photo.jpg","steps":[{"op":"camera","highlights":-12,"shadows":8}]}}
```
