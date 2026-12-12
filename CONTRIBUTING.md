# Contributing

Open a focused issue or PR with the goal, platform, expected output and reproduction steps. Use synthetic inputs and avoid photos, private paths, credentials and generated job directories. Follow [SECURITY.md](SECURITY.md) for private reports.

Build the [Mac](Agent/README.md) or [Windows](docs/windows.md) engine. Run the CLI self-test, `python Agent/test.py` and `python Agent/test_mcp.py` with the optional MCP dependency. For Windows run the native suite against the clean install. See the [workflow](.github/workflows/windows.yml) for exact test dependencies and the release package matrix.

Preserve public JSON names and exit behavior. When adding a field, update validation, schema, skill reference, capabilities, platform differences and tests together. Cover success, invalid input and publication failure. Test decoded pixels with defensible tolerances. Report untested cases. Pin and verify new dependencies and retain redistribution notices. Keep the Swift and C++ rendering pipelines separate from the shared Python orchestrator.
