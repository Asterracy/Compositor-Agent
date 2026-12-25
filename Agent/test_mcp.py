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
                caps = await client.call_tool("recipe_reference",{"section":"capabilities"})
                assert not caps.isError and "projectFormat" in caps.content[0].text
                recipe={"canvas":{"width":48,"height":48},"steps":[{"op":"shape","color":"#123456"}]}
                out=await client.call_tool("edit_document",{"mode":"run","recipe":recipe,"output":"test"})
                assert not out.isError and out.content[1].type=="image",out
                assert not (await client.call_tool("inspect_document",{"path":"test/result.comp","layers_only":True})).isError
                out=await client.call_tool("edit_document",{"recipe":recipe,"output":"../bad"})
                assert out.isError
                paths = ["test/result.png","test/preview.png"]
                group = await client.call_tool("edit_document",{"mode":"batch","recipe":{"steps":[]},
                                              "output":"series","inputs":paths})
                assert not group.isError and group.content[1].type=="image", group
                assert (Path(root)/"series"/"001"/"report.json").is_file()
                for request in [
                    {"mode":"batch","output":"bad","recipe":{"steps":[]}},
                    {"mode":"batch","output":"bad","inputs":[*paths,"../outside.png"],"recipe":{"steps":[]}},
                    {"mode":"batch","output":"bad","inputs":paths,"recipe":{"photo":{"cacheFrom":{"path":"../private"}}}},
                    {"mode":"run","output":"bad","inputs":paths,"recipe":recipe},
                    {"mode":"run","output":"test","recipe":recipe},
                    {"mode":"run","output":"test/result.comp/bad","recipe":recipe},
                    {"mode":"variants","output":"bad","recipe":dict(recipe,variants={"a":[{"op":"place","path":"../outside.png"}]})},
                    {"output":"bad","recipe":dict(recipe,steps=[{"op":"invert","mask":{"kind":"file","path":"../outside.png"}}])},
                    {"output":"bad","recipe":dict(recipe,steps=[{"op":"invert","mask":{"kind":"combine","masks":[
                        {"kind":"rect"},{"kind":"file","path":"../outside.png"}]}}])}
                ]:
                    denied = await client.call_tool("edit_document", request)
                    assert denied.isError and not (Path(root)/"bad").exists()
                print("MCP stdio OK: discovery, reference, save, image, inspect, batch, path refusal")

asyncio.run(asyncio.wait_for(test(), timeout=120))
