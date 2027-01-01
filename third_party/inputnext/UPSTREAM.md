# InputNext SDK provenance

The Core and Effects C ABI headers match both Windows archives from
[InputNext v1.7.0](https://github.com/osyka-yuri/InputNext/releases/tag/v1.7.0)
at commit [`cbf48b913d32df52ab13aa06eec0fe6cb68558d4`](https://github.com/osyka-yuri/InputNext/commit/cbf48b913d32df52ab13aa06eec0fe6cb68558d4).

| Archive | SHA-256 |
| --- | --- |
| `InputNext-1.7.0-windows-x64.zip` | `db0f7fc4da5f6523e84db7c7c9b747e0dd7153a87af61c61ddebe399e9f23a5f` |
| `InputNext-1.7.0-windows-x86.zip` | `4b3ef48afde2bb80ad3a2fd3fb43e0d41f5d6d35500a8bc374d4240f6279b07b` |

- `sdk/input_next_core.h` is stored at `include/input_next_core.h`.
- `sdk/input_next_effects.h` is stored at `include/input_next_effects.h`.

[`manifest.json`](manifest.json) records both source and vendored paths and SHA-256 hashes. CMake checks the
required paths and local header bytes on every configure. The optional revision is a source reference; it is not
checked during builds. No sibling checkout, Git history or source archive is required.

When an SDK release is available, verify its archive against the publisher's SHA-256 before extracting the
headers. Record the release version and archive hash here. For an unreleased SDK, record the source revision
as a development reference. Copy both headers without formatting or line-ending conversion, update their
manifest hashes, and run the SDK regression and layout tests. Review ABI changes and qualify the client against
the matching runtime packages on x86 and x64.
