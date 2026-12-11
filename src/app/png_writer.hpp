// openui_imgui_app — png_writer.hpp
// A dependency-free RGBA -> PNG writer. Pixels are emitted as zlib "stored" deflate
// blocks (BTYPE 00), so no compression library is linked; the file is still a valid,
// universally readable PNG. Small enough to keep header-only.
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace openui::app {

namespace png_detail {

inline uint32_t crcTableEntry(uint32_t index) {
  uint32_t c = index;
  for (int k = 0; k < 8; k++) c = (c & 1u) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
  return c;
}

inline const uint32_t* crcTable() {
  static uint32_t table[256];
  static bool built = false;
  if (!built) {
    for (uint32_t i = 0; i < 256; i++) table[i] = crcTableEntry(i);
    built = true;
  }
  return table;
}

inline uint32_t crc32(const uint8_t* data, size_t length, uint32_t seed = 0xFFFFFFFFu) {
  const uint32_t* table = crcTable();
  uint32_t c = seed;
  for (size_t i = 0; i < length; i++) c = table[(c ^ data[i]) & 0xFFu] ^ (c >> 8);
  return c;
}

inline uint32_t adler32(const uint8_t* data, size_t length) {
  uint32_t a = 1;
  uint32_t b = 0;
  for (size_t i = 0; i < length; i++) {
    a = (a + data[i]) % 65521u;
    b = (b + a) % 65521u;
  }
  return (b << 16) | a;
}

inline void push16(std::vector<uint8_t>& out, uint32_t value) {
  out.push_back(static_cast<uint8_t>(value & 0xFFu));
  out.push_back(static_cast<uint8_t>((value >> 8) & 0xFFu));
}

inline void push32(std::vector<uint8_t>& out, uint32_t value) {
  out.push_back(static_cast<uint8_t>(value & 0xFFu));
  out.push_back(static_cast<uint8_t>((value >> 8) & 0xFFu));
  out.push_back(static_cast<uint8_t>((value >> 16) & 0xFFu));
  out.push_back(static_cast<uint8_t>((value >> 24) & 0xFFu));
}

inline void pushBig32(std::vector<uint8_t>& out, uint32_t value) {
  out.push_back(static_cast<uint8_t>((value >> 24) & 0xFFu));
  out.push_back(static_cast<uint8_t>((value >> 16) & 0xFFu));
  out.push_back(static_cast<uint8_t>((value >> 8) & 0xFFu));
  out.push_back(static_cast<uint8_t>(value & 0xFFu));
}

// Writes one PNG chunk: length, type, payload, CRC(type + payload).
inline void writeChunk(std::vector<uint8_t>& out, const char* type, const std::vector<uint8_t>& body) {
  pushBig32(out, static_cast<uint32_t>(body.size()));
  const size_t typeStart = out.size();
  for (int i = 0; i < 4; i++) out.push_back(static_cast<uint8_t>(type[i]));
  out.insert(out.end(), body.begin(), body.end());
  const uint32_t crc = crc32(out.data() + typeStart, 4 + body.size()) ^ 0xFFFFFFFFu;
  pushBig32(out, crc);
}

// zlib stream holding stored deflate blocks: header, block headers + raw bytes, Adler32.
inline std::vector<uint8_t> deflateStored(const std::vector<uint8_t>& raw) {
  std::vector<uint8_t> out;
  out.reserve(raw.size() + raw.size() / 65535 * 5 + 16);
  out.push_back(0x78); // CMF: deflate, 32K window
  out.push_back(0x01); // FLG: no dict, fastest
  size_t offset = 0;
  const size_t maxBlock = 65535;
  do {
    const size_t remaining = raw.size() - offset;
    const size_t length = remaining > maxBlock ? maxBlock : remaining;
    const bool final = (offset + length) >= raw.size();
    out.push_back(final ? 0x01 : 0x00); // BFINAL + BTYPE 00 (stored)
    push16(out, static_cast<uint32_t>(length));
    push16(out, static_cast<uint32_t>(~length & 0xFFFFu));
    out.insert(out.end(), raw.begin() + static_cast<long>(offset),
               raw.begin() + static_cast<long>(offset + length));
    offset += length;
  } while (offset < raw.size());
  pushBig32(out, adler32(raw.data(), raw.size()));
  return out;
}

} // namespace png_detail

// Writes a top-down RGBA8 buffer as an 8-bit RGBA PNG. Returns false when the file
// cannot be opened or the arguments are invalid.
inline bool writePngRgba(const std::string& path, int width, int height,
                         const uint8_t* rgba) {
  if (width <= 0 || height <= 0 || rgba == nullptr) return false;

  const size_t stride = static_cast<size_t>(width) * 4u;
  std::vector<uint8_t> raw;
  raw.resize((stride + 1u) * static_cast<size_t>(height));
  for (int y = 0; y < height; y++) {
    uint8_t* row = raw.data() + static_cast<size_t>(y) * (stride + 1u);
    row[0] = 0; // filter type 0 (None)
    std::memcpy(row + 1, rgba + static_cast<size_t>(y) * stride, stride);
  }

  std::vector<uint8_t> png;
  const uint8_t signature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  png.insert(png.end(), signature, signature + 8);

  std::vector<uint8_t> ihdr;
  png_detail::pushBig32(ihdr, static_cast<uint32_t>(width));
  png_detail::pushBig32(ihdr, static_cast<uint32_t>(height));
  ihdr.push_back(8); // bit depth
  ihdr.push_back(6); // colour type: truecolour with alpha
  ihdr.push_back(0); // compression
  ihdr.push_back(0); // filter
  ihdr.push_back(0); // interlace
  png_detail::writeChunk(png, "IHDR", ihdr);
  png_detail::writeChunk(png, "IDAT", png_detail::deflateStored(raw));
  png_detail::writeChunk(png, "IEND", {});

  std::FILE* file = std::fopen(path.c_str(), "wb");
  if (file == nullptr) return false;
  const size_t written = std::fwrite(png.data(), 1, png.size(), file);
  std::fclose(file);
  return written == png.size();
}

// Convenience wrapper for a bottom-up OpenGL framebuffer readback.
inline bool writePngRgbaFlipped(const std::string& path, int width, int height,
                                const std::vector<uint8_t>& bottomUp) {
  if (bottomUp.size() < static_cast<size_t>(width) * static_cast<size_t>(height) * 4u)
    return false;
  const size_t stride = static_cast<size_t>(width) * 4u;
  std::vector<uint8_t> topDown(stride * static_cast<size_t>(height));
  for (int y = 0; y < height; y++) {
    const uint8_t* source = bottomUp.data() + static_cast<size_t>(height - 1 - y) * stride;
    std::memcpy(topDown.data() + static_cast<size_t>(y) * stride, source, stride);
  }
  return writePngRgba(path, width, height, topDown.data());
}

} // namespace openui::app
