# Licensing

**julie-46 is MPL-2.0** (the full text is `LICENSE`). Change a file here and distribute it, and MPL-2.0 section 3
asks you to publish that change to that file under MPL-2.0. Nothing else of your own is affected.

What it is built from is not in this repository, and stays under its own licence:

| Part | Where | Licence |
|---|---|---|
| fm1-base, the board and the device app | https://github.com/charlesvestal/fm1-base at `146c05c` | MPL-2.0 (`LICENSE`, `NOTICE`, `LICENSING.md` there) |
| felucca-bsp, the chip layer under it | https://github.com/hugelton/felucca-bsp at `eb01a61` | MPL-2.0, with two Apache-2.0 files from JieLi's AC79 SDK |
| JieLi's AC79 SDK, three files the package carries | `AC79NN_SDK_V1.2.1_2023-12-13` | Apache-2.0, JieLi's own terms; not part of this repository |
| julie-dsp, the Juno engine this DSP was copied from | https://github.com/j-o-r/julie-dsp | MPL-2.0, same author |
| juno106's `juno-dsp.js`, the JavaScript engine that preceded julie-dsp | local, same author | same project |

`app/PIN` records the fm1-base and felucca-bsp commits the last build was made against.

Every build writes them in: the firmware links fm1-base and felucca-bsp, and the package carries the three SDK files.
MPL-2.0 files may be combined with GPL-3.0 code (MPL-2.0 section 3.3), so a GPL firmware could take this tree; the
reverse is not true of the Apache-2.0 SDK files unless JieLi's terms allow it.

## The DSP in `dsp/engine`

These files carry no SPDX header of their own; they come from julie-dsp, are that project's MPL-2.0 work, and are
`app/fm1.toml`'s `o2` units — compiled only for this box. `app/tools/float_src.py` copies them into `app/build/gen/src`
with bare floating literals suffixed `.f`, so the JieLi compiler makes no soft-double calls; the copies are build
output, not source.

## The app in `app/`

`app/app.h` carries `SPDX-License-Identifier: MPL-2.0`. The rest of `app/` is the same author's work under the same
licence.

## Sounds

None. Every sound is made in code: there are no samples, no ROM banks and no recordings in this tree or in the
package.
