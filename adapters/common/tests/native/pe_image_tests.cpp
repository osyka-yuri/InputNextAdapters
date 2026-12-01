#include "common/native/pe_image.hpp"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <vector>

namespace {

using namespace inputnext::adapters::native;

template <class T>
void write_le(std::span<std::byte> buffer, std::size_t offset, T value) noexcept {
    std::memcpy(buffer.data() + offset, &value, sizeof(T));
}

struct SyntheticSectionSpec {
    std::uint32_t virtual_size{};
    std::uint32_t virtual_address{};
    std::uint32_t raw_size{};
    std::uint32_t characteristics{};
};

struct SyntheticPeOptions {
    std::uint16_t machine{pe_detail::file_machine_amd64};
    std::uint16_t optional_magic{pe_detail::optional_hdr64_magic};
    std::uint16_t optional_header_size{
        static_cast<std::uint16_t>(pe_detail::optional_header64_min_size)};
    std::uint32_t size_of_image{0x5000U};
    std::uint32_t size_of_headers{0x400U};
    std::uint32_t section_alignment{0x1000U};
    std::uint32_t lfanew{0x80U};
    std::size_t buffer_size{pe_header_probe_size};
};

std::vector<std::byte> build_synthetic_pe(std::span<const SyntheticSectionSpec> sections,
    const SyntheticPeOptions& options = {}) {
    std::vector<std::byte> image(options.buffer_size, std::byte{0});
    write_le<std::uint16_t>(image, 0U, pe_detail::dos_signature);
    write_le<std::int32_t>(image,
        pe_detail::dos_lfanew_offset,
        static_cast<std::int32_t>(options.lfanew));

    write_le<std::uint32_t>(image, options.lfanew, pe_detail::nt_signature);
    const std::size_t file_offset = options.lfanew + pe_detail::nt_file_header_offset;
    write_le<std::uint16_t>(image, file_offset + pe_detail::file_machine_offset, options.machine);
    write_le<std::uint16_t>(image,
        file_offset + pe_detail::file_sections_offset,
        static_cast<std::uint16_t>(sections.size()));
    write_le<std::uint16_t>(image,
        file_offset + pe_detail::file_optional_size_offset,
        options.optional_header_size);

    const std::size_t optional_offset = options.lfanew + pe_detail::nt_optional_header_offset;
    write_le<std::uint16_t>(image, optional_offset, options.optional_magic);
    write_le<std::uint32_t>(image,
        optional_offset + pe_detail::optional_section_alignment_offset,
        options.section_alignment);
    write_le<std::uint32_t>(image,
        optional_offset + pe_detail::optional_size_of_image_offset,
        options.size_of_image);
    write_le<std::uint32_t>(image,
        optional_offset + pe_detail::optional_size_of_headers_offset,
        options.size_of_headers);

    const std::size_t first_section = optional_offset + options.optional_header_size;
    for (std::size_t index = 0U; index < sections.size(); ++index) {
        const std::size_t entry = first_section + (index * pe_detail::section_header_size);
        write_le<std::uint32_t>(image,
            entry + pe_detail::section_virtual_size_offset,
            sections[index].virtual_size);
        write_le<std::uint32_t>(image,
            entry + pe_detail::section_virtual_address_offset,
            sections[index].virtual_address);
        write_le<std::uint32_t>(image,
            entry + pe_detail::section_raw_size_offset,
            sections[index].raw_size);
        write_le<std::uint32_t>(image,
            entry + pe_detail::section_characteristics_offset,
            sections[index].characteristics);
    }
    return image;
}

constexpr SyntheticPeOptions pe32_defaults(std::uint32_t size_of_image = 0x5000U) noexcept {
    return SyntheticPeOptions{
        .machine = pe_detail::file_machine_i386,
        .optional_magic = pe_detail::optional_hdr32_magic,
        .optional_header_size = static_cast<std::uint16_t>(pe_detail::optional_header32_min_size),
        .size_of_image = size_of_image,
        .size_of_headers = 0x400U,
        .section_alignment = 0x1000U,
        .lfanew = 0x130U,
        .buffer_size = pe_header_probe_size,
    };
}

constexpr std::array sample_sections{
    SyntheticSectionSpec{
        .virtual_size = 0x800U,
        .virtual_address = 0x1000U,
        .raw_size = 0xC00U,
        .characteristics = image_section_read | image_section_execute,
    },
    SyntheticSectionSpec{
        .virtual_size = 0x1000U,
        .virtual_address = 0x2000U,
        .raw_size = 0x1000U,
        .characteristics = image_section_read,
    },
    SyntheticSectionSpec{
        .virtual_size = 0x400U,
        .virtual_address = 0x3000U,
        .raw_size = 0x200U,
        .characteristics = image_section_read | image_section_write,
    },
    SyntheticSectionSpec{
        .virtual_size = 0x200U,
        .virtual_address = 0x4000U,
        .raw_size = 0x200U,
        .characteristics = image_section_read | image_section_discardable,
    },
};

} // namespace

TEST_CASE("common.pe_image.parses_valid_pe32_and_pe64_images", "[unit][common][pe_image]") {
    std::array<ImageSectionRange, pe_max_sections> parsed_sections{};
    PeImageSummary summary{};

    SECTION("parses valid PE32 image and resolves section RVA kinds") {
        const auto headers = build_synthetic_pe(sample_sections, pe32_defaults());
        REQUIRE(parse_pe32_sections(headers, parsed_sections, summary) == PeParseStatus::ok);
        CHECK(summary.image_size == 0x5000U);
        CHECK(summary.size_of_headers == 0x400U);
        CHECK(summary.section_alignment == 0x1000U);
        CHECK(summary.section_count == 4U);

        const std::span<const ImageSectionRange> active{parsed_sections.data(),
            summary.section_count};
        CHECK(section_contains_rva(active, summary.image_size, 0x17FFU, 1U, PeAddressKind::code));
        // Raw padding beyond VirtualSize must be excluded.
        CHECK_FALSE(
            section_contains_rva(active, summary.image_size, 0x1800U, 1U, PeAddressKind::code));
        CHECK(section_contains_rva(active, summary.image_size, 0x2000U, 4U, PeAddressKind::data));
        CHECK(section_contains_rva(active,
            summary.image_size,
            0x3000U,
            4U,
            PeAddressKind::writable_data));
        CHECK_FALSE(
            section_contains_rva(active, summary.image_size, 0x4010U, 4U, PeAddressKind::data));
        CHECK_FALSE(section_contains_rva(active,
            summary.image_size,
            0x33FCU,
            8U,
            PeAddressKind::writable_data));

        constexpr std::array rwx_section{
            ImageSectionRange{.rva = 0x1000U,
                .size = 0x100U,
                .characteristics =
                    image_section_read | image_section_write | image_section_execute},
        };
        CHECK(section_contains_rva(rwx_section, 0x2000U, 0x1010U, 1U, PeAddressKind::code));
        CHECK_FALSE(section_contains_rva(rwx_section, 0x2000U, 0x1010U, 1U, PeAddressKind::data));
        CHECK_FALSE(
            section_contains_rva(rwx_section, 0x2000U, 0x1010U, 1U, PeAddressKind::writable_data));
    }

    SECTION(
        "parses valid PE64 image including unaligned e_lfanew, large headers, and placeholders") {
        constexpr std::array empty_and_padded{
            SyntheticSectionSpec{
                .virtual_size = 0U,
                .virtual_address = 0U,
                .raw_size = 0U,
                .characteristics = image_section_read,
            },
            SyntheticSectionSpec{
                .virtual_size = 0U,
                .virtual_address = 0x1000U,
                .raw_size = 0x400U,
                .characteristics = image_section_read | image_section_execute,
            },
        };
        const auto pe64_opts = SyntheticPeOptions{.lfanew = 0x82U};
        const auto headers = build_synthetic_pe(empty_and_padded, pe64_opts);
        REQUIRE(parse_pe64_sections(headers, parsed_sections, summary) == PeParseStatus::ok);
        CHECK(summary.section_count == 1U);

        // SizeOfHeaders larger than the 4 KiB probe succeeds when all section headers fit.
        const auto large_declared_headers =
            build_synthetic_pe(std::span{sample_sections}.subspan(1U),
                {.size_of_headers = 0x1200U});
        REQUIRE(parse_pe64_sections(large_declared_headers, parsed_sections, summary) ==
                PeParseStatus::ok);
        CHECK(summary.section_count == 3U);
    }
}

TEST_CASE("common.pe_image.rejects_malformed_headers_and_architecture",
    "[unit][common][pe_image]") {
    std::array<ImageSectionRange, pe_max_sections> parsed_sections{};
    PeImageSummary summary{};
    const auto valid_pe32 = build_synthetic_pe(sample_sections, pe32_defaults());
    const auto valid_pe64 = build_synthetic_pe(sample_sections);

    SECTION("rejects missing, truncated, or corrupted DOS and NT headers") {
        CHECK(parse_pe32_sections({}, parsed_sections, summary) == PeParseStatus::header_too_small);
        CHECK(parse_pe32_sections(std::span{valid_pe32}.first(0x20U), parsed_sections, summary) ==
              PeParseStatus::header_too_small);

        auto bad_dos = valid_pe32;
        write_le<std::uint16_t>(bad_dos, 0U, 0x1234U);
        CHECK(parse_pe32_sections(bad_dos, parsed_sections, summary) ==
              PeParseStatus::invalid_dos_signature);

        auto overlap_lfanew = valid_pe32;
        write_le<std::int32_t>(overlap_lfanew, pe_detail::dos_lfanew_offset, 0x20);
        CHECK(parse_pe32_sections(overlap_lfanew, parsed_sections, summary) ==
              PeParseStatus::invalid_e_lfanew);

        auto oob_lfanew = valid_pe64;
        write_le<std::int32_t>(oob_lfanew, pe_detail::dos_lfanew_offset, 0xF80);
        CHECK(parse_pe64_sections(oob_lfanew, parsed_sections, summary) ==
              PeParseStatus::invalid_e_lfanew);

        auto bad_nt = valid_pe32;
        write_le<std::uint32_t>(bad_nt, 0x130U, 0x0000454EU);
        CHECK(parse_pe32_sections(bad_nt, parsed_sections, summary) ==
              PeParseStatus::invalid_nt_signature);
    }

    SECTION("enforces strict PE32 vs PE32+ machine, magic, and optional header size") {
        CHECK(parse_pe32_sections(valid_pe64, parsed_sections, summary) ==
              PeParseStatus::invalid_machine);
        CHECK(parse_pe64_sections(valid_pe32, parsed_sections, summary) ==
              PeParseStatus::invalid_machine);

        auto wrong_magic_32 = build_synthetic_pe(sample_sections, pe32_defaults());
        write_le<std::uint16_t>(wrong_magic_32,
            0x130U + pe_detail::nt_optional_header_offset,
            pe_detail::optional_hdr64_magic);
        CHECK(parse_pe32_sections(wrong_magic_32, parsed_sections, summary) ==
              PeParseStatus::invalid_optional_header);

        auto wrong_magic_64 = build_synthetic_pe(sample_sections);
        write_le<std::uint16_t>(wrong_magic_64,
            0x80U + pe_detail::nt_optional_header_offset,
            pe_detail::optional_hdr32_magic);
        CHECK(parse_pe64_sections(wrong_magic_64, parsed_sections, summary) ==
              PeParseStatus::invalid_optional_header);

        auto undersized_32 = pe32_defaults();
        undersized_32.optional_header_size = 0xDFU;
        CHECK(parse_pe32_sections(build_synthetic_pe(sample_sections, undersized_32),
                  parsed_sections,
                  summary) == PeParseStatus::invalid_optional_header);

        CHECK(parse_pe64_sections(
                  build_synthetic_pe(sample_sections, {.optional_header_size = 0xE0U}),
                  parsed_sections,
                  summary) == PeParseStatus::invalid_optional_header);
    }
}

TEST_CASE("common.pe_image.rejects_invalid_geometry_and_section_layout",
    "[unit][common][pe_image]") {
    std::array<ImageSectionRange, pe_max_sections> parsed_sections{};
    PeImageSummary summary{};
    constexpr std::array text_only{sample_sections[0]};

    SECTION("enforces alignment, power-of-two, and header bounds") {
        CHECK(parse_pe32_sections(build_synthetic_pe(text_only, pe32_defaults(0x2001U)),
                  parsed_sections,
                  summary) == PeParseStatus::invalid_image_geometry);
        CHECK(parse_pe64_sections(build_synthetic_pe(text_only, {.size_of_image = 0x2001U}),
                  parsed_sections,
                  summary) == PeParseStatus::invalid_image_geometry);

        CHECK(parse_pe64_sections(build_synthetic_pe(text_only, {.section_alignment = 0x3000U}),
                  parsed_sections,
                  summary) == PeParseStatus::invalid_image_geometry);
        CHECK(parse_pe64_sections(build_synthetic_pe(text_only, {.size_of_image = 0U}),
                  parsed_sections,
                  summary) == PeParseStatus::invalid_image_geometry);
        CHECK(parse_pe64_sections(build_synthetic_pe(text_only, {.size_of_headers = 0x6000U}),
                  parsed_sections,
                  summary) == PeParseStatus::invalid_image_geometry);
        CHECK(parse_pe64_sections(build_synthetic_pe(text_only, {.size_of_headers = 0x180U}),
                  parsed_sections,
                  summary) == PeParseStatus::invalid_image_geometry);
    }

    SECTION("rejects invalid section counts, overlaps, misalignment, and out-of-bounds ranges") {
        CHECK(parse_pe32_sections(build_synthetic_pe({}, pe32_defaults()),
                  parsed_sections,
                  summary) == PeParseStatus::invalid_section_count);

        const std::vector<SyntheticSectionSpec> too_many_sections(pe_max_sections + 1U);
        std::vector<ImageSectionRange> oversized_output(pe_max_sections + 32U);
        const auto headers_over_cap = build_synthetic_pe(too_many_sections,
            SyntheticPeOptions{
                .size_of_headers = 0x1200U,
                .buffer_size = 0x2000U,
            });
        CHECK(parse_pe64_sections(headers_over_cap, oversized_output, summary) ==
              PeParseStatus::invalid_section_count);

        const auto partial_table = build_synthetic_pe(sample_sections, {.size_of_headers = 0x1B0U});
        CHECK(parse_pe64_sections(partial_table, parsed_sections, summary) ==
              PeParseStatus::invalid_section_count);

        const auto valid_pe64 = build_synthetic_pe(sample_sections);
        CHECK(parse_pe64_sections(std::span{valid_pe64}.first(0x1B0U), parsed_sections, summary) ==
              PeParseStatus::header_too_small);

        constexpr std::array header_overlap{
            SyntheticSectionSpec{
                .virtual_size = 0x200U,
                .virtual_address = 0x200U,
                .raw_size = 0x200U,
                .characteristics = image_section_read,
            },
        };
        CHECK(parse_pe64_sections(build_synthetic_pe(header_overlap,
                                      {.size_of_image = 0x1000U, .section_alignment = 0x200U}),
                  parsed_sections,
                  summary) == PeParseStatus::invalid_section_entry);

        constexpr std::array misaligned{
            SyntheticSectionSpec{
                .virtual_size = 0x200U,
                .virtual_address = 0x1200U,
                .raw_size = 0x200U,
                .characteristics = image_section_read | image_section_execute,
            },
        };
        CHECK(parse_pe32_sections(build_synthetic_pe(misaligned, pe32_defaults()),
                  parsed_sections,
                  summary) == PeParseStatus::invalid_section_entry);

        CHECK(parse_pe32_sections(build_synthetic_pe(text_only, pe32_defaults(0x1000U)),
                  parsed_sections,
                  summary) == PeParseStatus::invalid_section_entry);

        constexpr std::array overlapping{
            SyntheticSectionSpec{
                .virtual_size = 0x1800U,
                .virtual_address = 0x1000U,
                .raw_size = 0x1800U,
                .characteristics = image_section_read | image_section_execute,
            },
            SyntheticSectionSpec{
                .virtual_size = 0x800U,
                .virtual_address = 0x2000U,
                .raw_size = 0x800U,
                .characteristics = image_section_read,
            },
        };
        CHECK(parse_pe32_sections(build_synthetic_pe(overlapping, pe32_defaults()),
                  parsed_sections,
                  summary) == PeParseStatus::invalid_section_entry);
    }
}
