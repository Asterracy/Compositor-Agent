import asyncio
from pathlib import Path
import sys
import tempfile
from mcp import ClientSession, StdioServerParameters
from mcp.client.stdio import stdio_client

async def test():
    server = str(Path(sys.argv[1]).resolve() if len(sys.argv)>1 else Path(__file__).resolve().with_name("server.py"))
    with tempfile.TemporaryDirectory() as root:
        params = StdioServerParameters(command=sys.executable,args=[server,root])
        async with stdio_client(params) as (reader, writer):
            async with ClientSession(reader,writer) as client:
                await client.initialize()
                assert len((await client.list_tools()).tools)==3
                assert not (await client.call_tool("recipe_reference",{})).isError
                recipe={"canvas":{"width":48,"height":48},"steps":[{"op":"shape","color":"#123456"}]}
                out=await client.call_tool("edit_document",{"mode":"run","recipe":recipe,"output":"test"})
                assert not out.isError and out.content[1].type=="image",out
                assert not (await client.call_tool("inspect_document",{"path":"test/result.comp","layers_only":True})).isError
                out=await client.call_tool("edit_document",{"recipe":recipe,"output":"../bad"})
                assert out.isError
                print("MCP stdio OK: discovery, reference, save, image, inspect, path refusal")

asyncio.run(asyncio.wait_for(test(), timeout=120))
