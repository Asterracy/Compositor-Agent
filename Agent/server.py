# /// script
# requires-python = ">=3.11"
# dependencies = ["mcp==1.30.0"]
# ///
"""Optional MCP stdio adapter. Launch with a dedicated working directory."""
import json
from pathlib import Path
import subprocess
import sys
from typing import Any, Literal
from mcp.server.fastmcp import FastMCP, Image

if len(sys.argv) != 2:
    raise SystemExit("Usage: uv run --script server.py WORKSPACE")
root = Path(sys.argv[1]).resolve(strict=True)
if not root.is_dir() or root == root.parent or root == Path.home():
    raise SystemExit("Choose a dedicated project directory")
cli = Path(__file__).resolve().with_name("cli.py")
mcp = FastMCP("Compositor Agent")

def local(value: str) -> str:
    if not isinstance(value,str) or not value or Path(value).anchor or (sys.platform == "win32" and ":" in value) or ".." in Path(value).parts:
        raise ValueError("Use a relative path within the project")
    resolved = (root/value).resolve()
    if not resolved.is_relative_to(root):
        raise ValueError("Path leaves the project")
    return str(resolved)

def invoke(*args, recipe=None):
    # Keep child processes off the MCP reader's pipe even for read-only commands.
    proc = subprocess.run([sys.executable,"-I",str(cli),*args],encoding="utf-8",capture_output=True,cwd=root,
                          input=json.dumps(recipe,allow_nan=False) if recipe is not None else "")
    if proc.returncode:
        raise ValueError(proc.stdout[:1500])
    return json.loads(proc.stdout)

@mcp.tool()
def recipe_reference(section: str = "schema") -> dict:
    """Use capabilities for platform limits, schema for all fields, or a section like camera or selections."""
    if section == "capabilities":
        return invoke("capabilities")
    schema = invoke("schema")
    if section == "schema":
        return schema
    if section not in schema:
        raise ValueError("Unknown schema section")
    return {section: schema[section]}

@mcp.tool()
def inspect_document(path: str, layers_only: bool=False) -> dict:
    """Read a project or image. Use layers_only on .comp for a fast metadata-only query."""
    return invoke("layers" if layers_only else "inspect",local(path))

@mcp.tool(structured_output=False)
def edit_document(recipe: dict[str,Any], output: str,
                  mode: Literal["preview","run","proxy","variants","proxy-variants","batch","proxy-batch"]="preview",
                  inputs: list[str] | None=None):
    """Write a fresh folder under the project. Use relative paths. For batch modes supply inputs and omit recipe.input."""
    batch = mode in ("batch","proxy-batch")
    if (batch and not inputs) or (not batch and inputs is not None):
        raise ValueError("Supply a nonempty inputs list for batch modes only")
    files = [local(path) for path in (inputs or [])]
    if "input" in recipe:
        recipe["input"] = local(recipe["input"])
    def resolve_paths(value):
        if isinstance(value,dict):
            for key, item in value.items():
                if key == "path":
                    value[key] = local(item)
                else:
                    resolve_paths(item)
        elif isinstance(value,list):
            for item in value:
                resolve_paths(item)
    resolve_paths(recipe)
    dest = local(output)
    if (root/output).is_symlink():
        raise ValueError("Output must be a new directory")
    answer = invoke(mode,"-",dest,*files,recipe=recipe)
    resources = [json.dumps(answer,ensure_ascii=False)]
    image = Path(dest)/("compare.png" if batch or mode.endswith("variants") else "preview.png")
    if image.is_file() and image.stat().st_size <= 4_000_000:
        resources.append(Image(path=image))
    return resources

if __name__=="__main__":
    mcp.run(transport="stdio")
