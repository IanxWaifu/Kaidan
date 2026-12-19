# Vendored libraries: upstream bases

Each folder here is a copy of an upstream project with Kaidan's own edits on
top. Their full upstream histories used to sit beside them as `.git-upstream`
folders (141 MB, mostly Dear ImGui's). Those were removed to keep the project
slim; this file records the commit each copy is based on instead.

To see what Kaidan changed in one of them, clone the upstream project, check
out the commit below and diff that tree against the folder here.

| Folder | Upstream | Base commit | Version |
|---|---|---|---|
| `imgui` | https://github.com/ocornut/imgui | `d15966ff6cb48adacaae2f6d40230b4194d8ea70` (2026-06-18) | v1.92.8 + 62 commits |
| `ygopro-core` | https://github.com/edo9300/ygopro-core | `0764db0c75b3d1d574880d365aa3695ab1f13b43` (2026-06-21) | v11.0 + 74 commits |
| `windbot` | https://github.com/ProjectIgnis/windbot | `bffe6b62679c8b2fafea8f59740e03a132517da4` (2026-08-27) | |

`lua` has no recorded upstream history.
