# Third-party notices

The code in this repository adapted from another project. The libraries the programs are built with are in the forge's
[THIRD_PARTY_NOTICES.md](https://github.com/arkeyan-forge/forge/blob/main/THIRD_PARTY_NOTICES.md). Paths are the forge's.

## Runtime: Xenia (adapted code)
- **Source**: Code adapted from Xenia / Xenia Canary (BSD 3-Clause). The adapted files are `runtime/d3d/xenos.cpp`, `runtime/d3d/xenos.h`, `consoles/xbox360/apu/xma_context.cpp`, `consoles/xbox360/apu/xma_context.h`, `runtime/host/portal_usb.cpp`, `common/host/art/xenos_texture.cpp` (the 2D tiling) and `consoles/xbox360/kernel/xmp.cpp` (see the comments in those files for the exact origin).
- **Copyright**: Copyright (c) 2015, Ben Vanik. Additional copyright notices in the adapted files: Copyright 2021 Ben Vanik; Copyright 2024 Xenia Canary.
- **Licence**: BSD 3-Clause License
- **Notes**: Adapted with attribution; no Xenia code is used for GPL purposes.

```text
Copyright (c) 2015, Ben Vanik.
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:
    * Redistributions of source code must retain the above copyright
      notice, this list of conditions and the following disclaimer.
    * Redistributions in binary form must reproduce the above copyright
      notice, this list of conditions and the following disclaimer in the
      documentation and/or other materials provided with the distribution.
    * Neither the name of the project nor the
      names of its contributors may be used to endorse or promote products
      derived from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL BEN VANIK BE LIABLE FOR ANY
DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```
