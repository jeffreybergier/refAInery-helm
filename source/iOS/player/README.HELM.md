# Independent Retro-DLP player fork

Source: Retro-DLP `e1d8e27f3a0f7adada455f8277450dcfccdb5877`,
`source/gui/iOS/player/` and the neighboring `RDLPDownloadedPlayerViewController`.
This is a copy, not a submodule or dependency. The upstream MIT notice and the
player bundle's Font Awesome notice are preserved here.

HELM reuses the AVPlayerLayer presentation extracted into
`RDLPPlayerVideoLayer.h`. The adapted `../RDLPDownloadedPlayerViewController.m`
owns one exact local item for `RFMediaPlayer`; `../media_adapter.m` connects it
to the shared `RFMediaSession`. HELM does not link the copied queue or UIKit
transport chrome: those predate the shared queue and SDL controls and remain
independently buildable with the imported regression tests. No Retro-DLP
library controller, download code or bookmark database is part of HELM.

After HELM's `ios-preview` compose build, use that same service to run:

```sh
podman compose run --rm --entrypoint python3 ios-preview source/iOS/player/tests/check.py
```

The portable duration/seek/bookmark assertions run on the host in the container;
the original UIKit/queue suites are compiled, analyzed and packaged for ARMv7
and ARM64, not executed. Only those isolated test apps need the AltivecCocoa
Font Awesome resources; the SDL-controlled production surface uses no glyphs
from that font. The test fixture is synthesized from a visual pattern and
silence; no media sample is vendored.
