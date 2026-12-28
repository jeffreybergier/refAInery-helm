MD4C release-0.5.2, mity/md4c commit 729e6b8b320caa96328968ab27d7db2235e4fb47.
Vendored src/md4c.{c,h}, src/entity.{c,h} and LICENSE.md. No HTML renderer.
One trailing space was removed from a comment in md4c.h.
Local change: md_push_container rejects a 65th container before allocation.
md_analyze_line retains original leading tabs in verbatim code instead of
expanding every tab to spaces before the text callback.
