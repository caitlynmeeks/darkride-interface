# MoltenVK in the Mac app: what it is and its licences

The Mac app of a build that can run Vulkan carries one file of other people's code for it:
`Contents/Frameworks/libMoltenVK.dylib`, MoltenVK 1.4.2 (Vulkan on Apple's Metal), the arm64 part of the
Vulkan SDK 1.4.363.1's `macOS/lib/libMoltenVK.dylib`. It is copied in by `cmake/macros/TargetMoltenVK.cmake`, which
pins both files by SHA-256. This folder's files go into the app's `Contents/Resources/licenses/MoltenVK`.

What the file holds, each at the revision MoltenVK db66022459ffb663aa2b50f6b018bc2e124f5edf names in its
`ExternalRevisions` folder, and its licence:

| Part | Revision | Licence | File here |
| --- | --- | --- | --- |
| MoltenVK (github.com/KhronosGroup/MoltenVK) | db66022459ffb663aa2b50f6b018bc2e124f5edf | Apache License 2.0 | LICENSE-Apache-2.0.txt |
| SPIRV-Cross (github.com/KhronosGroup/SPIRV-Cross) | 6c09849fe88c48eaed08413aa022aaa136a3a057 | Apache License 2.0 | LICENSE-Apache-2.0.txt |
| SPIRV-Tools (github.com/KhronosGroup/SPIRV-Tools) | 0d6fd73ca73830ccab5fa1f00ed5ed40124e2c55 | Apache License 2.0 | LICENSE-Apache-2.0.txt |
| SPIRV-Headers (github.com/KhronosGroup/SPIRV-Headers) | 29981f65241605e08b0ede4cfeb999fe3b723c6a | MIT-style (Khronos) | LICENSE-SPIRV-Headers.txt |
| Vulkan-Headers (github.com/KhronosGroup/Vulkan-Headers) | e3b1eec08173d6b825cd3ac88c885a63b621504a | Apache License 2.0 or MIT | LICENSE-Vulkan-Headers.md |
| cereal (github.com/USCiLab/cereal) | a56bad8bbb770ee266e930c95d37fff2a5be7fea | BSD 3-Clause | LICENSE-cereal.txt |

MoltenVK, SPIRV-Cross and SPIRV-Tools carry the same Apache License 2.0 text, kept here once. None of these
projects has a NOTICE file at those revisions. Each file here is its project's own licence file at the revision
above, unchanged:

- LICENSE-Apache-2.0.txt: sha256 cfc7749b96f63bd31c3c42b5c471bf756814053e847c10f3eb003417bc523d30
- LICENSE-SPIRV-Headers.txt: sha256 ea43b1de38a6f90c488800d66dec1ed671e68cda530266bc96951fb5b6307613
- LICENSE-Vulkan-Headers.md: sha256 95ad366d23fadf701d355bc45fb8b82ae2d700239471d35d41286ac3b08ff903
- LICENSE-cereal.txt: sha256 58604a126af6a671ea390ee3d5b3e42228aa59b2858fb7af1d5b20b31739ccbb
