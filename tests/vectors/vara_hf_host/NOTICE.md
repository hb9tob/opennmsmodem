VARA HF 4.9.0 host-port replies
===============================

command_replies.json and commands.json are VARA HF 4.9.0's replies to host commands, as recorded on its command
port. They come unchanged from xara (xara, vectors/host/), an independent open
VARA-compatible modem, under the licence below. tests/host_conformance.py checks opennmsmodem against them.

- command_replies.json: {"table": [{"sent", "state", "replies"}]}. "sent" is the bytes sent, line ending
  included; "replies" are the lines VARA answered; "A | B" stands for two lines, A then B; "(none)" for no
  answer; a list of several entries for answers seen on different runs.
- commands.json: {"call_rules": {"valid", "invalid"}, "vectors": [{"state", "line", "expect"}]}: a command line
  without its ending, and the lines answered.

Only the "idle" rows are checked (the "linked" ones need a link on the air).

MIT License

Copyright (c) 2026 x0rro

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
