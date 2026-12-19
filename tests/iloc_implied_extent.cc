/*
  libheif regression tests for iloc extents whose stored length is 0.

  ISO/IEC 14496-12 8.11.3: an extent_length of 0, and a missing length field
  when length_size is 0, means the extent runs to the end of the file
  (construction_method 0) or to the end of the 'idat' payload
  (construction_method 1). Only the last extent of an item may use that.

  MIT License

  Copyright (c) 2026 Dirk Farin <dirk.farin@gmail.com>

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
*/

#include "catch_amalgamated.hpp"
#include "libheif/heif.h"
#include "libheif/heif_items.h"
#include "test_utils.h"

#include <cstdint>
#include <cstring>
#include <vector>

namespace {

void patch_u32_be(std::vector<uint8_t>& file, size_t pos, uint32_t value)
{
  file[pos + 0] = static_cast<uint8_t>(value >> 24);
  file[pos + 1] = static_cast<uint8_t>(value >> 16);
  file[pos + 2] = static_cast<uint8_t>(value >> 8);
  file[pos + 3] = static_cast<uint8_t>(value);
}

std::vector<uint8_t> make_hdlr_null()
{
  std::vector<uint8_t> hdlr_payload;
  put_u32_be(hdlr_payload, 0);
  append_fourcc(hdlr_payload, "null");
  put_u32_be(hdlr_payload, 0);
  put_u32_be(hdlr_payload, 0);
  put_u32_be(hdlr_payload, 0);
  hdlr_payload.push_back(0);
  return make_box("hdlr", hdlr_payload, /*is_full_box=*/true);
}

std::vector<uint8_t> make_infe(uint16_t item_id)
{
  std::vector<uint8_t> infe_payload;
  put_u16_be(infe_payload, item_id);
  put_u16_be(infe_payload, 0);
  append_fourcc(infe_payload, "test");
  infe_payload.push_back(0);
  return make_box("infe", infe_payload, /*is_full_box=*/true, /*version=*/2);
}

std::vector<uint8_t> make_iinf_one(uint16_t item_id)
{
  std::vector<uint8_t> iinf_payload;
  put_u16_be(iinf_payload, 1);
  append(iinf_payload, make_infe(item_id));
  return make_box("iinf", iinf_payload, /*is_full_box=*/true);
}

std::vector<uint8_t> make_ftyp()
{
  std::vector<uint8_t> ftyp_payload;
  append_fourcc(ftyp_payload, "mif1");
  put_u32_be(ftyp_payload, 0);
  append_fourcc(ftyp_payload, "mif1");
  return make_box("ftyp", ftyp_payload);
}

// iloc version 0, one item, one extent. extent_length is 0, so the extent
// runs from extent_offset to EOF. The offset field is patched by the caller.
struct FileExtentFile
{
  std::vector<uint8_t> bytes;
  size_t extent_offset_pos = 0;
  size_t iloc_pos = 0;
};

FileExtentFile build_file_extent(const std::vector<uint8_t>& tail, uint32_t extent_offset)
{
  auto ftyp = make_ftyp();
  auto hdlr = make_hdlr_null();
  auto iinf = make_iinf_one(1);

  std::vector<uint8_t> iloc_payload;
  iloc_payload.push_back(0x44); // offset_size=4, length_size=4
  iloc_payload.push_back(0x00); // base_offset_size=0, reserved=0
  put_u16_be(iloc_payload, 1);  // item_count
  put_u16_be(iloc_payload, 1);  // item_ID
  put_u16_be(iloc_payload, 0);  // data_reference_index
  put_u16_be(iloc_payload, 1);  // extent_count
  const size_t offset_in_payload = iloc_payload.size();
  put_u32_be(iloc_payload, extent_offset);
  put_u32_be(iloc_payload, 0); // extent_length 0 => to EOF
  auto iloc = make_box("iloc", iloc_payload, /*is_full_box=*/true);

  std::vector<uint8_t> meta_payload;
  append(meta_payload, hdlr);
  append(meta_payload, iinf);
  append(meta_payload, iloc);
  auto meta = make_box("meta", meta_payload, /*is_full_box=*/true);

  FileExtentFile file;
  append(file.bytes, ftyp);
  append(file.bytes, meta);
  // meta full-box header is 12 bytes, iloc full-box header is 12 bytes.
  file.iloc_pos = ftyp.size() + 12 + hdlr.size() + iinf.size();
  file.extent_offset_pos = file.iloc_pos + 12 + offset_in_payload;
  append(file.bytes, tail);
  return file;
}

// iloc version 1 so construction_method can select the 'idat' box.
std::vector<uint8_t> build_idat_extent(uint32_t extent_offset, uint32_t extent_length,
                                       const std::vector<uint8_t>& idat_payload,
                                       int extent_count, uint32_t second_offset, uint32_t second_length)
{
  auto ftyp = make_ftyp();
  auto hdlr = make_hdlr_null();
  auto iinf = make_iinf_one(1);

  std::vector<uint8_t> iloc_payload;
  iloc_payload.push_back(0x44); // offset_size=4, length_size=4
  iloc_payload.push_back(0x00); // base_offset_size=0, index_size=0
  put_u16_be(iloc_payload, 1);  // item_count
  put_u16_be(iloc_payload, 1);  // item_ID
  put_u16_be(iloc_payload, 1);  // construction_method = 1 (idat offset)
  put_u16_be(iloc_payload, 0);  // data_reference_index
  put_u16_be(iloc_payload, static_cast<uint16_t>(extent_count));
  put_u32_be(iloc_payload, extent_offset);
  put_u32_be(iloc_payload, extent_length);
  if (extent_count > 1) {
    put_u32_be(iloc_payload, second_offset);
    put_u32_be(iloc_payload, second_length);
  }
  auto iloc = make_box("iloc", iloc_payload, /*is_full_box=*/true, /*version=*/1);
  auto idat = make_box("idat", idat_payload);

  std::vector<uint8_t> meta_payload;
  append(meta_payload, hdlr);
  append(meta_payload, iinf);
  append(meta_payload, iloc);
  append(meta_payload, idat);
  auto meta = make_box("meta", meta_payload, /*is_full_box=*/true);

  std::vector<uint8_t> file;
  append(file, ftyp);
  append(file, meta);
  return file;
}

struct ItemRead
{
  heif_error error{};
  std::vector<uint8_t> data;
};

ItemRead read_item(const std::vector<uint8_t>& file, uint64_t max_block = 0)
{
  ItemRead out;
  heif_context* ctx = heif_context_alloc();
  REQUIRE(ctx != nullptr);

  if (max_block != 0) {
    heif_security_limits* limits = heif_context_get_security_limits(ctx);
    limits->max_memory_block_size = max_block;
  }

  out.error = heif_context_read_from_memory(ctx, file.data(), file.size(), nullptr);
  if (out.error.code != heif_error_Ok) {
    heif_context_free(ctx);
    return out;
  }

  uint8_t* item_data = nullptr;
  size_t item_data_size = 0;
  out.error = heif_item_get_item_data(ctx, 1, nullptr, &item_data, &item_data_size);
  if (out.error.code == heif_error_Ok && item_data != nullptr) {
    out.data.assign(item_data, item_data + item_data_size);
  }
  heif_release_item_data(ctx, &item_data);
  heif_context_free(ctx);
  return out;
}

} // namespace


TEST_CASE("iloc extent_length 0 reads through the end of the file")
{
  const std::vector<uint8_t> tail = {'p', 'a', 'y', 'l', 'o', 'a', 'd'};
  // Placeholder offset; patched to the first byte of the tail once the
  // file length is known. The length field stays 0.
  FileExtentFile file = build_file_extent(tail, 0);
  REQUIRE(file.extent_offset_pos + 4 <= file.bytes.size());
  REQUIRE(std::memcmp(file.bytes.data() + file.iloc_pos + 4, "iloc", 4) == 0);
  const uint32_t tail_pos = static_cast<uint32_t>(file.bytes.size() - tail.size());
  patch_u32_be(file.bytes, file.extent_offset_pos, tail_pos);

  ItemRead got = read_item(file.bytes);
  REQUIRE(got.error.code == heif_error_Ok);
  REQUIRE(got.data == tail);
}


TEST_CASE("iloc length_size 0 implies the length of a file extent")
{
  auto ftyp = make_ftyp();
  auto hdlr = make_hdlr_null();
  auto iinf = make_iinf_one(1);

  std::vector<uint8_t> iloc_payload;
  iloc_payload.push_back(0x40); // offset_size=4, length_size=0
  iloc_payload.push_back(0x00);
  put_u16_be(iloc_payload, 1);
  put_u16_be(iloc_payload, 1);
  put_u16_be(iloc_payload, 0); // data_reference_index
  put_u16_be(iloc_payload, 1); // extent_count
  const size_t offset_in_payload = iloc_payload.size();
  put_u32_be(iloc_payload, 0); // extent_offset, no extent_length field
  auto iloc = make_box("iloc", iloc_payload, /*is_full_box=*/true);

  std::vector<uint8_t> meta_payload;
  append(meta_payload, hdlr);
  append(meta_payload, iinf);
  append(meta_payload, iloc);
  auto meta = make_box("meta", meta_payload, /*is_full_box=*/true);

  std::vector<uint8_t> file;
  append(file, ftyp);
  append(file, meta);
  const size_t extent_offset_pos = ftyp.size() + 12 + hdlr.size() + iinf.size() + 12 + offset_in_payload;
  const std::vector<uint8_t> tail = {1, 2, 3, 4};
  const uint32_t tail_pos = static_cast<uint32_t>(file.size());
  append(file, tail);
  patch_u32_be(file, extent_offset_pos, tail_pos);

  ItemRead got = read_item(file);
  REQUIRE(got.error.code == heif_error_Ok);
  REQUIRE(got.data == tail);
}


TEST_CASE("iloc extent_length 0 past EOF is rejected")
{
  FileExtentFile file = build_file_extent({}, 0);
  patch_u32_be(file.bytes, file.extent_offset_pos, static_cast<uint32_t>(file.bytes.size() + 16));

  ItemRead got = read_item(file.bytes);
  REQUIRE(got.error.code == heif_error_Invalid_input);
  REQUIRE(got.error.subcode == heif_suberror_End_of_data);
}


TEST_CASE("iloc extent_length 0 reads the whole idat payload")
{
  const std::vector<uint8_t> payload = {0x00, 0x00, 0x02, 0x03, 0x02, 0x00, 0x02, 0x58};
  auto file = build_idat_extent(0, 0, payload, 1, 0, 0);

  ItemRead got = read_item(file);
  REQUIRE(got.error.code == heif_error_Ok);
  REQUIRE(got.data == payload);
}


TEST_CASE("iloc extent_length 0 reads the idat payload from the given offset")
{
  const std::vector<uint8_t> payload = {'A', 'B', 'C', 'D', 'E', 'F'};
  auto file = build_idat_extent(2, 0, payload, 1, 0, 0);

  ItemRead got = read_item(file);
  REQUIRE(got.error.code == heif_error_Ok);
  const std::vector<uint8_t> expect = {'C', 'D', 'E', 'F'};
  REQUIRE(got.data == expect);
}


TEST_CASE("an explicit idat extent length is not extended to the end of idat")
{
  const std::vector<uint8_t> payload = {'A', 'B', 'C', 'D', 'E', 'F'};
  auto file = build_idat_extent(1, 3, payload, 1, 0, 0);

  ItemRead got = read_item(file);
  REQUIRE(got.error.code == heif_error_Ok);
  const std::vector<uint8_t> expect = {'B', 'C', 'D'};
  REQUIRE(got.data == expect);
}


TEST_CASE("only the last iloc extent may have an implied length")
{
  const std::vector<uint8_t> payload = {'A', 'B', 'C', 'D'};
  // First extent length 0, then another extent. The zero length is not last.
  auto file = build_idat_extent(0, 0, payload, 2, 0, 2);

  ItemRead got = read_item(file);
  REQUIRE(got.error.code == heif_error_Invalid_input);
}


TEST_CASE("an implied iloc extent is still bounded by the memory block limit")
{
  std::vector<uint8_t> tail(64, 0x5a);
  FileExtentFile file = build_file_extent(tail, 0);
  const uint32_t tail_pos = static_cast<uint32_t>(file.bytes.size() - tail.size());
  patch_u32_be(file.bytes, file.extent_offset_pos, tail_pos);

  ItemRead got = read_item(file.bytes, /*max_block=*/16);
  REQUIRE(got.error.code == heif_error_Memory_allocation_error);
  REQUIRE(got.error.subcode == heif_suberror_Security_limit_exceeded);
}
