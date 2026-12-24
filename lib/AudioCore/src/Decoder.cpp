#include "Decoder.h"

#include "Codecs.h"

namespace audio {

bool formatSupported(Format fmt) {
  switch (fmt) {
    case Format::Mp3:
    case Format::Flac:
    case Format::Wav:
      return true;
    case Format::Mp4Aac:
    case Format::Unknown:
      break;
  }
  return false;
}

const char* decoderName(Format fmt) {
  switch (fmt) {
    case Format::Mp3:
      return "MP3, minimp3";
    case Format::Flac:
      return "FLAC, dr_flac";
    case Format::Wav:
      return "WAV";
    case Format::Mp4Aac:
    case Format::Unknown:
      break;
  }
  return "none";
}

Decoder* makeDecoder(Format fmt) {
  switch (fmt) {
    case Format::Mp3:
      return newMp3Decoder();
    case Format::Flac:
      return newFlacDecoder();
    case Format::Wav:
      return newWavDecoder();
    case Format::Mp4Aac:
    case Format::Unknown:
      break;
  }
  return nullptr;
}

void destroyDecoder(Decoder* d) { delete d; }

}  // namespace audio
