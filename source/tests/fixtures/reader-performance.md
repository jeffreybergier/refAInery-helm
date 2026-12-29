# Diagnosing the missing captions in the community archive

The Tuesday ingest report points to **two independent failures**. The first stalled the indexer after the scanner finished a batch; the second affected caption rendering in the public catalogue. Neither explains the silence in the alert channel. I walked the archive from the recorded manifest rather than relying on the dashboard, which groups all three under the same green status light. This note separates the observations, the proposed repairs, and the checks the next shift can run without touching the original recordings.

> **Decision for this shift:** keep the published catalogue readable, suspend automatic promotion of captions for the affected collection, and retain the draft transcripts. Do not recopy the audio. The master files match the hashes on both vault copies.

Follow the [handover guide](https://example.invalid/guide) for operator permissions; the example commands below deliberately use a disposable workspace. Labels such as `verified` describe our evidence, not the language or dialect of the speaker. Keep the distinction visible when you summarize results.

## Where the pipeline stopped

A film reel enters on a paper inventory slip. The slip gets scanned beside a colour card, and the resulting JPEG is bundled with a thumbnail, two time indexes, and the filename assigned at the recording desk. The catalogue importer does not publish the slip itself. Instead, a deterministic transform removes the colour card and joins the remaining image with the transcript's time range. If either index outlives the bundle that created it, the join can appear successful while pointing six seconds into the wrong reel.

- [x] Compare the reel count with the sealed manifest from the recording desk.
- [x] Compare the opening frame on reels with nearly identical titles.
- [ ] Send the language reviewers an excerpt of the disputed minute, not a link to the whole rehearsal.
  - Include the final pause; it makes the next speaker's interruption clearer.
  - Keep the original notes even after the approved translation has arrived.

| Component | Observation | Proposed action | Responsible role | Exit condition |
| --- | --- | --- | --- | --- |
| Inventory desk | Four envelopes were sleeved together | Split the scans without renaming the scans | Registrar | Each reel has one signed label |
| Caption join | Time base changes after the listening break | Calculate the offset from the next spoken marker | Audio operator | Cue list remains strictly increasing |
| Public player | Accent fallback changes the glyph widths | Rebuild the text atlas on the target display | Catalogue maintainer | Two names with combining marks fit without clipping |
| Status digest | Only counts approved transcripts | Add a separate incomplete lane | Shift lead | Drafts remain visible to reviewers only |

The first mismatch appears after the producer says _reel three_. At that point the waveform includes eight seconds of room sound: a chair moves to the left, then the speaker briefly tests the microphone. These sounds were intentionally retained. A trim based on amplitude would delete the evidence we need to identify the next cue. The easiest objective check is the sharp click of the slate, which can be located in either channel independently of the spoken introduction.

```python
from dataclasses import dataclass
from fractions import Fraction

@dataclass(frozen=True)
class Cue:
    reel: str
    start: Fraction
    finish: Fraction
    speaker: str
    caption: str

def move_window(cue, previous_slate, next_slate):
    offset = next_slate - previous_slate  # Preserve fractional frames across the recording desk and the listening room.
    return Cue(cue.reel, cue.start + offset, cue.finish + offset, cue.speaker, cue.caption)

pending = move_window(Cue('sunroom', Fraction(315, 24), Fraction(409, 24), 'Mika', 'The second bell rang.'), Fraction(0), Fraction(3, 24))
assert pending.start < pending.finish
```

## Visual review across scripts

日本語の字幕は、句読点の直前で改行しないことと、引用符の直後に不自然な空白を入れないことを確認してください。「音を残す」という記録は、無音を削除してよいという意味ではありません。展示室の時計が止まった時刻と、録音の途中で聞こえるチャイムの時刻は別々に扱います。見学者向けの説明には、ひらがなと漢字の読みやすさを優先し、人名の読み方は担当者に確かめてください。

العنوان في الفهرس ليس حرفياً، لكنه يحافظ على المعنى الذي اختارته المتحدثة. عند نقل المقاطع من سجل المراجعة إلى العرض، لا تعكس ترتيب الأرقام أو الأقواس. العبارة **لا تحذف الوقفة** تخص التسجيل الأصلي، أمّا النسخة المختصرة للزوار فيمكن أن تعرض توقيتاً مختلفاً بوضوح بجانب المقطع.

En français, la fiche décrit à la fois la **prise de son** et la salle accessible au public. Les voyelles conservent leurs accents dans « quatrième étage » ; l'entrée `Cafe&#x301;` représente le même graphème qu'une lettre précomposée, mais ne doit pas perdre la marque lors d'une coupure. Le code affiché à côté du titre ne fait pas partie de la phrase à copier. En cas de doute sur le tiret, consulter le carnet relié plutôt que de corriger l'orthographe sans en parler.

हिंदी शीर्षक में क्ष और संयुक्त वर्णों को एक साथ रखें; समीक्षा के लिए फ़ाइल नाम और स्क्रीन पर दिखने वाला नाम अलग हैं। जब स्क्रीन संकरी हो जाए, तब भी पंक्ति के अंत में मात्रा अलग नहीं दिखनी चाहिए। पुराने फ़ॉन्ट में यदि कोई अक्षर उपलब्ध न हो तो वैकल्पिक फ़ॉन्ट उपयोग करें, पर शब्दों की सूची हाथ से बदलने की ज़रूरत नहीं है। The annotation 👩‍💻 follows the reviewing volunteer, and the flags 🇯🇵 and 🇫🇷 mark language desks rather than the speaker's origin.

### Before handing the monitor back

1. Confirm the exhibit heading, author credit, and chapter timestamp are on separate lines where the script requires it.
2. In the kiosk view, drag the third column fully into view, then return to the start of the table and check the name of the volunteer.
3. Tap the last word of a wrapped cross-reference and verify that the destination uses its own path, not the title copied from the neighbouring link.
4. Copy the log excerpt and compare the leading tabs and the two spaces after the prompt. The clipboard must not collapse visible indentation.

---

## An incident replay from the listening room

The small room has two terminals. The desk nearest the window reads from an image created for the afternoon shift; the other uses the no-network fallback with a copied catalogue. At 14:12 the catalogue item arrived on the window terminal with a thumbnail but no caption. The same request on the fallback terminal returned an earlier caption and an offline badge. That difference is expected. What surprised the reviewers was that reopening the same record after the badge disappeared still showed the wrong cut until they visited a different title and returned. The thumbnail never went missing, so a test that checks only `ready` cannot reproduce it.

The recording carried the following label in the paper ledger: _Conversations in the stairwell, selection B_. Another recording selected for the same week starts in the stairwell and ends in the loading bay. Both scans quote the phrase “there goes the lift,” but only the selection beneath the blue sleeve includes the speaker holding a shopping bag. It is tempting to use the phrase as a key. The stable identity is the reel accession and the signed take number, neither of which changes when a volunteer adjusts spelling.

> Mariam's note, 15:05: The lower monitor reset its zoom when the projector was connected. The first few lines were still readable, but the cue being discussed moved out of view. Please keep the spoken phrase anchored during a resize rather than attempting to keep the same physical row number.

The importer generated a new index while the review overlay was open. The overlay retained a snapshot of the unapproved wording; the screen behind it advanced to a corrected time stamp. When the new index replaced the overlay's source, the author could still press the cancel button, which returned to the same reel. We want that navigation preserved, but any deferred action must be tied to the authenticated version that is still on screen. An unchanged title is not proof that the text underneath is unchanged.

```text
scan     reel=12  channel=left   sample=48000  segment=applause-before-intermission
listen   reel=12  channel=right  sample=48000  segment=announcement-after-return
join     cue=J-73 range=19404..19752 delta=-36  reason=slate correction at cut
publish  reel=12  tier=review    caption=hold   reason=second reader has not yet checked the pause
```

### What the public player is allowed to know

The export contains the description, agreed caption and approved thumbnail. For a story marked as still being translated, it also includes the translator's chosen credit, which may be an organisation rather than an individual. The filenames of drafts, phone numbers on envelopes, and private comments never belong in the export. The catalogue will use an inert image placeholder if a structured slot lacks the corresponding artwork; do not fetch a replacement from arbitrary text in a caption.

The search view looks deceptively simple because an accented name has to be found by either the spelling on the producer's note or the form preferred by the speaker. Both aliases are useful, but treating them as interchangeable display text makes our font tests ineffective. Preserve the chosen spelling at the presentation boundary. For index matching, it is fine to normalize an internal query separately, provided neither its result nor the section title is substituted for the original.

## Operations checklist for Thursday

| Desk | Before doors open | After the final tour |
| --- | --- | --- |
| Welcome | Confirm the short catalogue address on the printed map | Hold any uncollected headsets for the morning team |
| Listening | Set the maximum volume using the sample interview | Return both wired adapters to their labelled drawers |
| Translation | Flag captions requiring a second reader | Export agreed wording without personal annotations |
| Repair | Test selection and copy in portrait orientation | Note any rows that were hard to reach at small sizes |

If the player looks frozen when opening a long report, distinguish time spent choosing the report from time spent preparing the first readable lines. The program should not wait for the last footnote to finish wrapping before it lets the visitor start reading. Likewise, a visitor who swipes several screens and then reverses should not need to pay the same formatting cost twice. The available bottom edge must represent the real end of the report, not a guess based on the amount that happens to be visible.

The accessibility review should test the narrow display at standard zoom and again after increasing system text size. Reviewers are not asked to compare the line breaks between operating systems, only to ensure each platform draws what it measures. Pay attention to right-to-left fragments beside `2027-01-14`, mixed Latin and Japanese punctuation, and the thin underline below a hyperlink. Tapping near the invisible margin to the right of a label should not activate the destination. A tap deliberately held long enough to become a drag is neither a copy nor an activation.

### Notes for the volunteers who prepare the physical room

Leave a gap beside the adjustable chair so the standing microphone does not block its path. The headsets with blue ties go with the low amplifier; yellow ties go with the mixing console. The labels say left and right from the listener's point of view, not the technician's. When testing the cue bell, make sure you can also hear the lower voice near the door. If the projector changes input unexpectedly, pause the rehearsal and take the controller back to the desk rather than changing every device at once.

**On returning to the recording:** check that the line with the argument about the umbrella still displays its original emphasis. The copy in circulation last week contained ~~missing ending~~ a question mark. The discarded transcription used a full stop, changing the sense of the dialogue. You can hear the rise in pitch near the far wall, but not in the softer channel. Mark both snippets as candidates for trainees; only the agreed one belongs in the published captions.

## Appendix: synthetic recovery drill

A reviewer can follow the drill using a temporary directory and the invented reel names in this note. Unpack the rehearsal bundle into a fresh copy, read the plain manifest, compare the first two cues, and ask another person to point to the item without saying its title. Then rewrap the window from a narrow portrait shape to a wide horizontal one while the second cue is visible. The same cue should remain near the top and retain its own link. If the previous cue moves onto the same row, use the first painted span rather than the header at the start of the document to decide where to resume reading.

```sh
scratch=$(mktemp -d)
printf '%s\n' 'stairwell-B' 'landing-A' 'east-window' > "$scratch/reels.txt"
awk 'length($0) > 0 { printf "%04d\t%s\n", NR, $0 }' "$scratch/reels.txt" > "$scratch/numbered.tsv"
diff -u "$scratch/reels.txt" <(cut -f2 "$scratch/numbered.tsv")
```

A last set of translations came back at the end of the exercise. In the Spanish transcript, “se oye el carro al fondo” is a description of background sound, not an instruction to move the trolley. In the German transcript, „oben rechts“ identifies the archive label, not a control. The Italian reviewer wrote _rileggere ad alta voce_ beside the last line; this was an internal reminder for the actors and not part of the caption. All three should survive copying into the private review record without altering their accents, angle marks, or whitespace.

### Closing the desk

When the tour finishes, return the paper ledger to the drawer that locks from the inside. The cabinet catalogues have different keys, which is why we do not label a key simply “archive.” Unplug the test monitor before using the long extension in the stairwell. Add any correction that affects tomorrow's release to the printed shift summary, including the accession, cut, and which desk agreed to it. If no one can reproduce the correction, retain the old copy and report the ambiguity to the registrar instead of silently promoting the draft.

The last item is the [release acknowledgement](https://example.invalid/guide), after the characters **終章** and a final sentence: The lantern was still burning.
