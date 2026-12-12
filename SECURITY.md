# Security

Report vulnerabilities privately through GitHub's **Security → Report a vulnerability** if enabled. Otherwise contact the repository owner through a private channel or request one in a public issue without sensitive details. Include version, OS, affected command and a minimal synthetic reproducer. Never send original photographs, tokens, real job reports or absolute personal paths.

Use only trusted local recipes, images and project packages. Run with ordinary user permissions. The CLI runs with the caller's file access. The MCP workspace is a convenience boundary for trusted clients, not a sandbox against hostile local processes. Grant access only to the intended project. Reports, recipes and previews can expose personal information to connected agents.

Verify downloaded artifacts against SHA256SUMS from the matching release. This beta has no distributor signature or Apple notarization. Do not turn off platform protections. The current beta is the maintenance target. No automatic updater, telemetry or network image service is included in the editor.

The packaging check rejects build workspace and user profile paths, likely credentials and unexpected media in the runtime. Upstream binaries contain vendor compilation paths in diagnostics, including Qt's build tree, Microsoft's toolchain paths and CPython's build directory. These are vendor strings, not locations read from the installing user's machine. Do not patch signed vendor libraries to remove them.
