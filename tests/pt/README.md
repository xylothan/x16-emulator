# ProcessorTests fixtures

`wdc65c02.bin` and `816-emu.bin` are committed. They are the converted form of
SingleStepTests/ProcessorTests: 100 cases per opcode, taken as a prefix of each
opcode's file.

They are committed rather than downloaded because the conversion is 2.6 MB and
the JSON it comes from is 3.6 GB across the suites. Downloading that on every CI
run cost eight minutes and a cache dependency, and made the tests impossible to
run offline.

## Provenance

- 65C02: https://github.com/SingleStepTests/65x02 — `wdc65c02/v1`, MIT licensed,
  Copyright (c) 2024 Thomas Harte et al.
- 65816: https://github.com/SingleStepTests/65816 — `v1`, MIT licensed,
  Copyright (c) Thomas Harte, et al

The cases are measurements of what the hardware does with a given starting
state. What is committed here is our own encoding of those measurements, in the
format documented in `pt_convert.py`, not a copy of the upstream files.

Both are under The MIT License (MIT):

    Copyright (c) 2024 Thomas Harte et al
    Copyright (c) Thomas Harte, et al

    Permission is hereby granted, free of charge, to any person obtaining a copy
    of this software and associated documentation files (the "Software"), to deal
    in the Software without restriction, including without limitation the rights
    to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
    copies of the Software, and to permit persons to whom the Software is
    furnished to do so, subject to the following conditions:

    The above copyright notice and this permission notice shall be included in all
    copies or substantial portions of the Software.

    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
    IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
    FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
    AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
    LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
    OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
    SOFTWARE.

## Regenerating

    python tests/fetch_pt.py --force
    python tests/fetch_pt.py --force --variant 816-emu

The JSON lands in `tests/pt/<variant>/` and is not committed. Cases are taken as
a prefix rather than sampled, so any machine produces the same fixture and the
exact per-opcode counts in the baselines stay meaningful.

Deeper runs are a local matter: `--cases 10000` uses everything upstream has.
Do not commit the result, because a baseline built for one case count cannot be
compared against a run at another, and the test says so rather than guessing.
