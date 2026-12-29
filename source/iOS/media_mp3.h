#ifndef RF_IOS_MEDIA_MP3_H
#define RF_IOS_MEDIA_MP3_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct {
  unsigned size, bitrate, sample_rate, side_info;
} RFIOSMP3Frame;

static inline RFIOSMP3Frame rf_ios_mp3_frame(const unsigned char *p)
{
  unsigned version = (p[1] >> 3) & 3U, rate = (p[2] >> 2) & 3U;
  /* Layer III, no CRC. Avoid handling free-format or reserved headers. */
  if (p[0] != 0xff || (p[1] & 0xe7) != 0xe3 || version == 1 || rate == 3)
    return (RFIOSMP3Frame){0};
  static const unsigned rates[] = {44100, 48000, 32000};
  static const unsigned mpeg1[] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
  static const unsigned mpeg2[] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0};
  unsigned hz = rates[rate] / (version == 3 ? 1 : version == 2 ? 2 : 4);
  unsigned kbps = (version == 3 ? mpeg1 : mpeg2)[p[2] >> 4];
  if (!kbps) return (RFIOSMP3Frame){0};
  unsigned mono = (p[3] >> 6) == 3;
  return (RFIOSMP3Frame){ .size = (version == 3 ? 144000U : 72000U) * kbps / hz + ((p[2] >> 1) & 1U),
    .bitrate = kbps, .sample_rate = hz, .side_info = version == 3 ? (mono ? 17U : 32U) : (mono ? 9U : 17U) };
}

static inline uint32_t rf_ios_mp3_be32(const unsigned char *p)
{
  return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* iOS 6 uses the first frame's bitrate even if it is a silent Info frame.
 * Only bypass that frame for a verified, higher-bitrate CBR Info layout.
 * Otherwise keep the original bytes (especially for Xing/VBR and padding). */
static inline size_t rf_ios_mp3_legacy_offset(const unsigned char *bytes, size_t length)
{
  if (!bytes || length < 10) return 0;
  size_t lead = 0;
  if (!memcmp(bytes, "ID3", 3)) {
    if (bytes[3] < 2 || bytes[3] > 4 || (bytes[5] & 0x10)) return 0; /* no footer */
    for (unsigned i = 6; i < 10; ++i) {
      if (bytes[i] & 0x80) return 0;
      lead = (lead << 7) | bytes[i];
    }
    lead += 10;
    if (lead > length - 4) return 0;
  }
  const unsigned char *tag = bytes + lead;
  size_t remaining = length - lead;
  RFIOSMP3Frame head = rf_ios_mp3_frame(tag);
  unsigned info = 4 + head.side_info;
  if (head.size < info + 16 || head.size > remaining - 4) return 0;
  for (unsigned i = 4; i < info; ++i) if (tag[i]) return 0;
  if (memcmp(tag + info, "Info", 4) || (rf_ios_mp3_be32(tag + info + 4) & 3U) != 3 ||
      rf_ios_mp3_be32(tag + info + 12) != remaining) return 0;
  uint32_t frames = rf_ios_mp3_be32(tag + info + 8);
  const unsigned char *audio = tag + head.size;
  size_t payload = remaining - head.size;
  RFIOSMP3Frame first = rf_ios_mp3_frame(audio);
  if (first.size < 4 || first.sample_rate != head.sample_rate || first.side_info != head.side_info ||
      first.bitrate >= head.bitrate || frames < 2 || payload % first.size || payload / first.size != frames)
    return 0;
  RFIOSMP3Frame second = rf_ios_mp3_frame(audio + first.size);
  RFIOSMP3Frame last = rf_ios_mp3_frame(audio + payload - first.size);
  if (second.size != first.size || second.sample_rate != first.sample_rate || second.bitrate != first.bitrate ||
      last.size != first.size || last.sample_rate != first.sample_rate || last.bitrate != first.bitrate)
    return 0;
  return lead + head.size;
}
#endif
