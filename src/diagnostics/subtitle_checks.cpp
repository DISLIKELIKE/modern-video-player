#include "diagnostics/subtitle_checks.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <system_error>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwrite.h>
#include <wrl/client.h>
#endif

#include "app/subtitle_policy_text.h"
#include "demuxer.h"
#include "diagnostics/diagnostic_support.h"
#include "subtitle/libass_probe.h"
#include "subtitle/subtitle_font_registry.h"
#include "video_player.h"

namespace vp::diagnostics {

bool runEmbeddedSubtitleCheck(const std::string& media_file) {
    const subtitle::EmbeddedSubtitleLoadResult result = subtitle::loadBestEmbeddedSubtitleTrack(media_file);
    const bool pass = result.loaded && !result.items.empty();
    std::string first_text = result.items.empty() ? std::string("none") : result.items.front().text;
    std::replace(first_text.begin(), first_text.end(), '\r', ' ');
    std::replace(first_text.begin(), first_text.end(), '\n', ' ');

    std::cout << "embedded-subtitle-check.path=" << media_file << std::endl;
    std::cout << "embedded-subtitle-check.subtitle_stream_found="
              << (result.subtitle_stream_found ? "true" : "false") << std::endl;
    std::cout << "embedded-subtitle-check.supported_stream_found="
              << (result.supported_stream_found ? "true" : "false") << std::endl;
    std::cout << "embedded-subtitle-check.loaded=" << (result.loaded ? "true" : "false") << std::endl;
    std::cout << "embedded-subtitle-check.stream_index=" << result.stream_index << std::endl;
    std::cout << "embedded-subtitle-check.codec_name="
              << (result.codec_name.empty() ? "unknown" : result.codec_name) << std::endl;
    std::cout << "embedded-subtitle-check.language="
              << (result.language.empty() ? "und" : result.language) << std::endl;
    std::cout << "embedded-subtitle-check.title="
              << (result.title.empty() ? "none" : result.title) << std::endl;
    std::cout << "embedded-subtitle-check.source_label="
              << (result.source_label.empty() ? "none" : result.source_label) << std::endl;
    std::cout << "embedded-subtitle-check.item_count=" << result.items.size() << std::endl;
    std::cout << "embedded-subtitle-check.bitmap_codec="
              << (result.bitmap_codec ? "true" : "false") << std::endl;
    std::cout << "embedded-subtitle-check.bitmap_item_count=" << result.bitmap_item_count << std::endl;
    std::cout << "embedded-subtitle-check.bitmap_rect_count=" << result.bitmap_rect_count << std::endl;
    std::cout << "embedded-subtitle-check.bitmap_multi_rect_item_count="
              << result.bitmap_multi_rect_item_count << std::endl;
    std::cout << "embedded-subtitle-check.bitmap_max_rects_per_item="
              << result.bitmap_max_rects_per_item << std::endl;
    std::cout << "embedded-subtitle-check.first_text=" << first_text << std::endl;
    std::cout << "embedded-subtitle-check.result=" << (pass ? "PASS" : "FAIL") << std::endl;
    return pass;
}

bool runEmbeddedSubtitleSelectCheck(const std::string& media_file, int stream_index) {
    const std::vector<subtitle::EmbeddedSubtitleTrackInfo> tracks = subtitle::listEmbeddedSubtitleTracks(media_file);
    auto selected_track_it = std::find_if(
        tracks.begin(),
        tracks.end(),
        [stream_index](const subtitle::EmbeddedSubtitleTrackInfo& track) {
            return track.stream_index == stream_index;
        });

    const bool stream_listed = selected_track_it != tracks.end();
    const bool stream_supported = stream_listed && selected_track_it->supported_codec;
    const subtitle::EmbeddedSubtitleLoadResult result =
        subtitle::loadEmbeddedSubtitleTrack(media_file, stream_index);
    const bool pass = stream_listed && stream_supported &&
                      result.loaded && !result.items.empty() &&
                      result.stream_index == stream_index;

    std::string first_text = result.items.empty() ? std::string("none") : result.items.front().text;
    std::replace(first_text.begin(), first_text.end(), '\r', ' ');
    std::replace(first_text.begin(), first_text.end(), '\n', ' ');

    std::cout << "embedded-subtitle-select-check.path=" << media_file << std::endl;
    std::cout << "embedded-subtitle-select-check.requested_stream_index=" << stream_index << std::endl;
    std::cout << "embedded-subtitle-select-check.track_count=" << tracks.size() << std::endl;
    std::cout << "embedded-subtitle-select-check.stream_listed="
              << (stream_listed ? "true" : "false") << std::endl;
    std::cout << "embedded-subtitle-select-check.stream_supported="
              << (stream_supported ? "true" : "false") << std::endl;
    std::cout << "embedded-subtitle-select-check.loaded=" << (result.loaded ? "true" : "false") << std::endl;
    std::cout << "embedded-subtitle-select-check.stream_index=" << result.stream_index << std::endl;
    std::cout << "embedded-subtitle-select-check.codec_name="
              << (result.codec_name.empty() ? "unknown" : result.codec_name) << std::endl;
    std::cout << "embedded-subtitle-select-check.language="
              << (result.language.empty() ? "und" : result.language) << std::endl;
    std::cout << "embedded-subtitle-select-check.title="
              << (result.title.empty() ? "none" : result.title) << std::endl;
    std::cout << "embedded-subtitle-select-check.item_count=" << result.items.size() << std::endl;
    std::cout << "embedded-subtitle-select-check.bitmap_codec="
              << (result.bitmap_codec ? "true" : "false") << std::endl;
    std::cout << "embedded-subtitle-select-check.bitmap_item_count=" << result.bitmap_item_count << std::endl;
    std::cout << "embedded-subtitle-select-check.bitmap_rect_count=" << result.bitmap_rect_count << std::endl;
    std::cout << "embedded-subtitle-select-check.bitmap_multi_rect_item_count="
              << result.bitmap_multi_rect_item_count << std::endl;
    std::cout << "embedded-subtitle-select-check.bitmap_max_rects_per_item="
              << result.bitmap_max_rects_per_item << std::endl;
    std::cout << "embedded-subtitle-select-check.first_text=" << first_text << std::endl;
    std::cout << "embedded-subtitle-select-check.result=" << (pass ? "PASS" : "FAIL") << std::endl;
    return pass;
}

bool runEmbeddedSubtitleListCheck(const std::string& media_file) {
    Demuxer demuxer;
    const bool open_ok = demuxer.open(media_file);
    const std::vector<subtitle::EmbeddedSubtitleTrackInfo> tracks =
        open_ok ? subtitle::listEmbeddedSubtitleTracks(media_file) : std::vector<subtitle::EmbeddedSubtitleTrackInfo>{};
    const int best_stream_index = subtitle::selectBestEmbeddedSubtitleStream(tracks);
    const size_t supported_track_count = static_cast<size_t>(std::count_if(
        tracks.begin(), tracks.end(), [](const subtitle::EmbeddedSubtitleTrackInfo& track) {
            return track.supported_codec;
        }));
    const size_t supported_text_track_count = static_cast<size_t>(std::count_if(
        tracks.begin(), tracks.end(), [](const subtitle::EmbeddedSubtitleTrackInfo& track) {
            return track.supported_text_codec;
        }));
    const size_t supported_bitmap_track_count = static_cast<size_t>(std::count_if(
        tracks.begin(), tracks.end(), [](const subtitle::EmbeddedSubtitleTrackInfo& track) {
            return track.supported_bitmap_codec;
        }));

    std::cout << "embedded-subtitle-list.path=" << media_file << std::endl;
    std::cout << "embedded-subtitle-list.open_ok=" << (open_ok ? "true" : "false") << std::endl;
    std::cout << "embedded-subtitle-list.track_count=" << tracks.size() << std::endl;
    std::cout << "embedded-subtitle-list.supported_track_count=" << supported_track_count << std::endl;
    std::cout << "embedded-subtitle-list.supported_text_track_count=" << supported_text_track_count << std::endl;
    std::cout << "embedded-subtitle-list.supported_bitmap_track_count=" << supported_bitmap_track_count << std::endl;
    std::cout << "embedded-subtitle-list.best_stream_index=" << best_stream_index << std::endl;
    for (size_t i = 0; i < tracks.size(); ++i) {
        const subtitle::EmbeddedSubtitleTrackInfo& track = tracks[i];
        const std::string prefix = "embedded-subtitle-list.track" + std::to_string(i);
        std::cout << prefix << ".stream_index=" << track.stream_index << std::endl;
        std::cout << prefix << ".codec_name="
                  << (track.codec_name.empty() ? "unknown" : track.codec_name) << std::endl;
        std::cout << prefix << ".language="
                  << (track.language.empty() ? "und" : track.language) << std::endl;
        std::cout << prefix << ".title="
                  << (track.title.empty() ? "none" : track.title) << std::endl;
        std::cout << prefix << ".supported="
                  << (track.supported_codec ? "true" : "false") << std::endl;
        std::cout << prefix << ".supported_text="
                  << (track.supported_text_codec ? "true" : "false") << std::endl;
        std::cout << prefix << ".supported_bitmap="
                  << (track.supported_bitmap_codec ? "true" : "false") << std::endl;
        std::cout << prefix << ".is_default="
                  << (track.is_default ? "true" : "false") << std::endl;
        std::cout << prefix << ".is_forced="
                  << (track.is_forced ? "true" : "false") << std::endl;
        std::cout << prefix << ".is_hearing_impaired="
                  << (track.is_hearing_impaired ? "true" : "false") << std::endl;
    }

    const bool pass = open_ok;
    std::cout << "embedded-subtitle-list.result=" << (pass ? "PASS" : "FAIL") << std::endl;
    demuxer.close();
    return pass;
}

bool runLibassShapingCheck(const std::string& subtitle_file) {
    const subtitle::LibassShapingProbeSummary summary = subtitle::probeLibassShaping(subtitle_file);
    const bool linux_platform = summary.supported_platform;
    const bool result = summary.supported_platform &&
                        summary.file_accessible &&
                        summary.parser_supported_extension &&
                        summary.library_initialized &&
                        summary.renderer_initialized &&
                        summary.track_loaded &&
                        summary.events_loaded &&
                        summary.rendered_output;

    std::cout << "libass-shaping-check.path=" << subtitle_file << std::endl;
    std::cout << "libass-shaping-check.platform=" << (linux_platform ? "Linux" : "NonLinux") << std::endl;
    std::cout << "libass-shaping-check.platform_ok=" << (linux_platform ? "true" : "false") << std::endl;
    std::cout << "libass-shaping-check.file_accessible=" << (summary.file_accessible ? "true" : "false") << std::endl;
    std::cout << "libass-shaping-check.parser_supported_extension="
              << (summary.parser_supported_extension ? "true" : "false") << std::endl;
    std::cout << "libass-shaping-check.library_initialized="
              << (summary.library_initialized ? "true" : "false") << std::endl;
    std::cout << "libass-shaping-check.renderer_initialized="
              << (summary.renderer_initialized ? "true" : "false") << std::endl;
    std::cout << "libass-shaping-check.track_loaded=" << (summary.track_loaded ? "true" : "false") << std::endl;
    std::cout << "libass-shaping-check.events_loaded=" << (summary.events_loaded ? "true" : "false") << std::endl;
    std::cout << "libass-shaping-check.sampled_timestamps=" << summary.sampled_timestamps << std::endl;
    std::cout << "libass-shaping-check.changed_frames=" << summary.changed_frames << std::endl;
    std::cout << "libass-shaping-check.rendered_images=" << summary.rendered_images << std::endl;
    std::cout << "libass-shaping-check.max_image_width=" << summary.max_image_width << std::endl;
    std::cout << "libass-shaping-check.max_image_height=" << summary.max_image_height << std::endl;
    std::cout << "libass-shaping-check.rendered_output="
              << (summary.rendered_output ? "true" : "false") << std::endl;
    std::cout << "libass-shaping-check.error="
              << (summary.error.empty() ? std::string("none") : summary.error) << std::endl;
    std::cout << "libass-shaping-check.result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

bool runEmbeddedSubtitleLivePacketCheck(const std::string& media_file, int stream_index, int max_packets) {
    const size_t safe_max_packets =
        max_packets > 0 ? static_cast<size_t>(max_packets) : static_cast<size_t>(120);
    const subtitle::EmbeddedSubtitleLivePacketProbeResult summary =
        subtitle::probeEmbeddedSubtitleLivePacketPath(media_file, stream_index, safe_max_packets);

    const bool result = summary.input_opened &&
                        summary.subtitle_stream_found &&
                        summary.supported_stream_found &&
                        summary.decoder_opened &&
                        summary.subtitle_packets_read > 0 &&
                        summary.monotonic_timestamps &&
                        summary.produced_output;

    std::cout << "embedded-subtitle-live-packet-check.path=" << media_file << std::endl;
    std::cout << "embedded-subtitle-live-packet-check.requested_stream_index=" << stream_index << std::endl;
    std::cout << "embedded-subtitle-live-packet-check.max_packets=" << summary.max_packets << std::endl;
    std::cout << "embedded-subtitle-live-packet-check.input_opened="
              << (summary.input_opened ? "true" : "false") << std::endl;
    std::cout << "embedded-subtitle-live-packet-check.subtitle_stream_found="
              << (summary.subtitle_stream_found ? "true" : "false") << std::endl;
    std::cout << "embedded-subtitle-live-packet-check.supported_stream_found="
              << (summary.supported_stream_found ? "true" : "false") << std::endl;
    std::cout << "embedded-subtitle-live-packet-check.decoder_opened="
              << (summary.decoder_opened ? "true" : "false") << std::endl;
    std::cout << "embedded-subtitle-live-packet-check.stream_index=" << summary.stream_index << std::endl;
    std::cout << "embedded-subtitle-live-packet-check.codec=" << summary.codec_name << std::endl;
    std::cout << "embedded-subtitle-live-packet-check.packets_read=" << summary.packets_read << std::endl;
    std::cout << "embedded-subtitle-live-packet-check.subtitle_packets_read="
              << summary.subtitle_packets_read << std::endl;
    std::cout << "embedded-subtitle-live-packet-check.decoded_text_events="
              << summary.decoded_text_events << std::endl;
    std::cout << "embedded-subtitle-live-packet-check.decoded_bitmap_rects="
              << summary.decoded_bitmap_rects << std::endl;
    std::cout << "embedded-subtitle-live-packet-check.monotonic_timestamps="
              << (summary.monotonic_timestamps ? "true" : "false") << std::endl;
    std::cout << "embedded-subtitle-live-packet-check.produced_output="
              << (summary.produced_output ? "true" : "false") << std::endl;
    std::cout << "embedded-subtitle-live-packet-check.eof_reached="
              << (summary.eof_reached ? "true" : "false") << std::endl;
    std::cout << "embedded-subtitle-live-packet-check.result=" << (result ? "PASS" : "FAIL") << std::endl;
    return result;
}

bool runAttachmentFontCheck(const std::string& media_file) {
    Demuxer demuxer;
    const bool open_ok = demuxer.open(media_file);
    const AVFormatContext* format_ctx = open_ok ? demuxer.getFormatContext() : nullptr;
    const subtitle::SubtitleFontRegistrationSummary summary =
        subtitle::ensureMediaAttachmentFontsRegistered(media_file, format_ctx);

    const bool has_font_attachments = summary.discovered_attachment_stream_count > 0;
    const bool extraction_ok = has_font_attachments &&
                               summary.extracted_file_count == summary.discovered_attachment_stream_count &&
                               summary.invalid_attachment_stream_count == 0;
    const bool registration_ok = has_font_attachments &&
                                 summary.registered_file_count == summary.extracted_file_count;
    const bool result = open_ok && extraction_ok && registration_ok;

    std::cout << "attachment-font-check.path=" << media_file << std::endl;
    std::cout << "attachment-font-check.open_ok=" << (open_ok ? "true" : "false") << std::endl;
    std::cout << "attachment-font-check.attachment_streams=" << summary.discovered_attachment_stream_count << std::endl;
    std::cout << "attachment-font-check.extracted_file_count=" << summary.extracted_file_count << std::endl;
    std::cout << "attachment-font-check.registered_file_count=" << summary.registered_file_count << std::endl;
    std::cout << "attachment-font-check.invalid_attachment_stream_count="
              << summary.invalid_attachment_stream_count << std::endl;
    std::cout << "attachment-font-check.cache_path="
              << (summary.extraction_cache_path.empty() ? "none" : summary.extraction_cache_path) << std::endl;
    std::cout << "attachment-font-check.extracted_font_files="
              << (summary.extracted_font_files.empty() ? "none" : joinTopN(summary.extracted_font_files)) << std::endl;
    std::cout << "attachment-font-check.registered_font_files="
              << (summary.registered_font_files.empty() ? "none" : joinTopN(summary.registered_font_files)) << std::endl;
    std::cout << "attachment-font-check.result=" << (result ? "PASS" : "FAIL") << std::endl;

    subtitle::releaseMediaAttachmentFonts(media_file);
    demuxer.close();
    return result;
}

bool runDirectWriteFontCollectionCheck(const std::string& media_file) {
#if defined(_WIN32)
    Demuxer demuxer;
    const bool open_ok = demuxer.open(media_file);
    const AVFormatContext* format_ctx = open_ok ? demuxer.getFormatContext() : nullptr;
    const subtitle::SubtitleFontRegistrationSummary sidecar_summary =
        subtitle::ensureSubtitleFontsRegistered(media_file);
    const subtitle::SubtitleFontRegistrationSummary attachment_summary =
        subtitle::ensureMediaAttachmentFontsRegistered(media_file, format_ctx);

    Microsoft::WRL::ComPtr<IDWriteFactory> dwrite_factory;
    const HRESULT factory_hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
                                                   __uuidof(IDWriteFactory),
                                                   reinterpret_cast<IUnknown**>(dwrite_factory.GetAddressOf()));
    const bool factory_ok = SUCCEEDED(factory_hr) && dwrite_factory != nullptr;

    Microsoft::WRL::ComPtr<IDWriteFontCollection> custom_collection;
    subtitle::SubtitleDirectWriteCollectionSummary collection_summary{};
    if (factory_ok) {
        collection_summary = subtitle::buildDirectWriteSubtitleFontCollection(
            dwrite_factory.Get(),
            custom_collection.GetAddressOf());
    } else {
        collection_summary.attempted = true;
        collection_summary.error = "DWriteCreateFactory failed";
    }

    const bool has_registered_fonts =
        collection_summary.registered_font_file_count > 0 ||
        sidecar_summary.registered_file_count > 0 ||
        attachment_summary.registered_file_count > 0;
    const bool pass = open_ok &&
                      factory_ok &&
                      (!has_registered_fonts || collection_summary.collection_created);

    std::cout << "directwrite-font-collection-check.path=" << media_file << std::endl;
    std::cout << "directwrite-font-collection-check.open_ok=" << (open_ok ? "true" : "false") << std::endl;
    std::cout << "directwrite-font-collection-check.factory_ok=" << (factory_ok ? "true" : "false") << std::endl;
    std::cout << "directwrite-font-collection-check.factory_hr=" << static_cast<long>(factory_hr) << std::endl;
    std::cout << "directwrite-font-collection-check.sidecar_registered_file_count="
              << sidecar_summary.registered_file_count << std::endl;
    std::cout << "directwrite-font-collection-check.attachment_registered_file_count="
              << attachment_summary.registered_file_count << std::endl;
    std::cout << "directwrite-font-collection-check.registered_font_file_count="
              << collection_summary.registered_font_file_count << std::endl;
    std::cout << "directwrite-font-collection-check.added_font_file_count="
              << collection_summary.added_font_file_count << std::endl;
    std::cout << "directwrite-font-collection-check.factory3_available="
              << (collection_summary.factory3_available ? "true" : "false") << std::endl;
    std::cout << "directwrite-font-collection-check.collection_created="
              << (collection_summary.collection_created ? "true" : "false") << std::endl;
    std::cout << "directwrite-font-collection-check.error="
              << (collection_summary.error.empty() ? "none" : collection_summary.error) << std::endl;
    std::cout << "directwrite-font-collection-check.result=" << (pass ? "PASS" : "FAIL") << std::endl;

    subtitle::releaseMediaAttachmentFonts(media_file);
    demuxer.close();
    return pass;
#else
    (void)media_file;
    std::cout << "directwrite-font-collection-check.supported_platform=false" << std::endl;
    std::cout << "directwrite-font-collection-check.result=FAIL" << std::endl;
    return false;
#endif
}

bool runEmbeddedSubtitlePolicyCheck(const std::string& media_file,
                                    const subtitle::EmbeddedSubtitleSelectionPolicy& policy) {
    Demuxer demuxer;
    const bool open_ok = demuxer.open(media_file);
    const std::vector<subtitle::EmbeddedSubtitleTrackInfo> tracks =
        open_ok ? subtitle::listEmbeddedSubtitleTracks(media_file) : std::vector<subtitle::EmbeddedSubtitleTrackInfo>{};
    const size_t supported_track_count = static_cast<size_t>(std::count_if(
        tracks.begin(), tracks.end(), [](const subtitle::EmbeddedSubtitleTrackInfo& track) {
            return track.supported_codec;
        }));
    const size_t policy_candidate_count = static_cast<size_t>(std::count_if(
        tracks.begin(),
        tracks.end(),
        [&policy](const subtitle::EmbeddedSubtitleTrackInfo& track) {
            if (!track.supported_codec) {
                return false;
            }
            if (policy.forced_policy == subtitle::EmbeddedSubtitleForcedPolicy::OnlyForced && !track.is_forced) {
                return false;
            }
            if (policy.sdh_policy == subtitle::EmbeddedSubtitleSdhPolicy::OnlySdh && !track.is_hearing_impaired) {
                return false;
            }
            return true;
        }));
    const int selected_stream_index = subtitle::selectBestEmbeddedSubtitleStream(tracks, policy);
    const subtitle::EmbeddedSubtitleLoadResult result =
        selected_stream_index >= 0 ? subtitle::loadEmbeddedSubtitleTrack(media_file, selected_stream_index)
                                   : subtitle::EmbeddedSubtitleLoadResult{};

    const bool selected_stream_loaded = selected_stream_index >= 0 && result.loaded;
    const bool pass = open_ok && ((policy_candidate_count == 0 && selected_stream_index < 0) ||
                                  (policy_candidate_count > 0 && selected_stream_loaded));

    std::cout << "embedded-subtitle-policy-check.path=" << media_file << std::endl;
    std::cout << "embedded-subtitle-policy-check.open_ok=" << (open_ok ? "true" : "false") << std::endl;
    std::cout << "embedded-subtitle-policy-check.preferred_languages="
              << app::preferredSubtitleLanguagesToConfigValue(policy.preferred_languages) << std::endl;
    std::cout << "embedded-subtitle-policy-check.forced_policy="
              << app::embeddedSubtitleForcedPolicyName(policy.forced_policy) << std::endl;
    std::cout << "embedded-subtitle-policy-check.sdh_policy="
              << app::embeddedSubtitleSdhPolicyName(policy.sdh_policy) << std::endl;
    std::cout << "embedded-subtitle-policy-check.track_count=" << tracks.size() << std::endl;
    std::cout << "embedded-subtitle-policy-check.supported_track_count=" << supported_track_count << std::endl;
    std::cout << "embedded-subtitle-policy-check.policy_candidate_count=" << policy_candidate_count << std::endl;
    std::cout << "embedded-subtitle-policy-check.selected_stream_index=" << selected_stream_index << std::endl;
    std::cout << "embedded-subtitle-policy-check.selected_loaded=" << (selected_stream_loaded ? "true" : "false")
              << std::endl;
    std::cout << "embedded-subtitle-policy-check.selected_language="
              << (result.language.empty() ? "und" : result.language) << std::endl;
    std::cout << "embedded-subtitle-policy-check.selected_title="
              << (result.title.empty() ? "none" : result.title) << std::endl;
    std::cout << "embedded-subtitle-policy-check.selected_item_count=" << result.items.size() << std::endl;
    std::cout << "embedded-subtitle-policy-check.result=" << (pass ? "PASS" : "FAIL") << std::endl;

    demuxer.close();
    return pass;
}

bool runSubtitleOwnershipCheck(const std::string& media_file) {
    const subtitle::EmbeddedSubtitleLoadResult embedded_probe = subtitle::loadBestEmbeddedSubtitleTrack(media_file);

    std::error_code ec;
    std::filesystem::path temp_dir = std::filesystem::temp_directory_path(ec);
    if (ec || temp_dir.empty()) {
        temp_dir = std::filesystem::path("build") / "tmp";
    }
    std::filesystem::create_directories(temp_dir, ec);
    const uint64_t nonce = static_cast<uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path external_subtitle_path =
        temp_dir / ("subtitle-ownership-check-" + std::to_string(nonce) + ".srt");

    bool temp_subtitle_written = false;
    {
        std::ofstream output(external_subtitle_path.string(), std::ios::trunc);
        if (output.good()) {
            output << "1\n";
            output << "00:00:00,100 --> 00:00:01,400\n";
            output << "OWNERSHIP_EXTERNAL_1\n\n";
            output << "2\n";
            output << "00:00:01,600 --> 00:00:02,800\n";
            output << "OWNERSHIP_EXTERNAL_2\n";
            temp_subtitle_written = output.good();
        }
    }

    auto normalizePathForCompare = [](const std::string& path_value) {
        if (path_value.empty()) {
            return std::string();
        }
        std::error_code path_ec;
        const std::filesystem::path raw = std::filesystem::path(path_value).lexically_normal();
        const std::filesystem::path canonical = std::filesystem::weakly_canonical(raw, path_ec);
        const std::filesystem::path effective = path_ec ? raw : canonical;
        return toLower(effective.u8string());
    };

    VideoPlayer player;
    const bool open_ok = player.open(media_file);
    const std::string active_source_before_external = open_ok ? player.activeSubtitleSourcePath() : std::string();
    const size_t active_count_before_external = open_ok ? player.activeSubtitleItemCount() : 0U;
    const bool embedded_active_before_external =
        active_count_before_external > 0 && active_source_before_external.rfind("embedded:", 0) == 0;

    const bool external_loaded =
        open_ok && temp_subtitle_written && player.loadExternalSubtitle(external_subtitle_path.string());
    const std::string active_source_with_external = open_ok ? player.activeSubtitleSourcePath() : std::string();
    const size_t active_count_with_external = open_ok ? player.activeSubtitleItemCount() : 0U;
    const bool external_precedence_ok =
        external_loaded && player.hasExternalSubtitle() &&
        normalizePathForCompare(active_source_with_external) ==
            normalizePathForCompare(external_subtitle_path.string()) &&
        active_count_with_external > 0;

    if (open_ok) {
        player.clearExternalSubtitle();
    }
    const std::string active_source_after_clear = open_ok ? player.activeSubtitleSourcePath() : std::string();
    const size_t active_count_after_clear = open_ok ? player.activeSubtitleItemCount() : 0U;
    const bool fallback_to_embedded_ok =
        open_ok && !player.hasExternalSubtitle() && active_source_after_clear.rfind("embedded:", 0) == 0 &&
        active_count_after_clear == active_count_before_external && active_count_after_clear > 0;

    player.close();
    std::filesystem::remove(external_subtitle_path, ec);

    const bool pass = open_ok && embedded_probe.loaded && temp_subtitle_written &&
                      embedded_active_before_external && external_precedence_ok && fallback_to_embedded_ok;

    std::cout << "subtitle-ownership-check.path=" << media_file << std::endl;
    std::cout << "subtitle-ownership-check.open_ok=" << (open_ok ? "true" : "false") << std::endl;
    std::cout << "subtitle-ownership-check.embedded_probe_loaded=" << (embedded_probe.loaded ? "true" : "false")
              << std::endl;
    std::cout << "subtitle-ownership-check.temp_subtitle_written="
              << (temp_subtitle_written ? "true" : "false") << std::endl;
    std::cout << "subtitle-ownership-check.active_source_before_external="
              << (active_source_before_external.empty() ? "none" : active_source_before_external) << std::endl;
    std::cout << "subtitle-ownership-check.active_count_before_external=" << active_count_before_external << std::endl;
    std::cout << "subtitle-ownership-check.embedded_active_before_external="
              << (embedded_active_before_external ? "true" : "false") << std::endl;
    std::cout << "subtitle-ownership-check.external_loaded=" << (external_loaded ? "true" : "false") << std::endl;
    std::cout << "subtitle-ownership-check.external_precedence_ok="
              << (external_precedence_ok ? "true" : "false") << std::endl;
    std::cout << "subtitle-ownership-check.active_source_after_clear="
              << (active_source_after_clear.empty() ? "none" : active_source_after_clear) << std::endl;
    std::cout << "subtitle-ownership-check.active_count_after_clear=" << active_count_after_clear << std::endl;
    std::cout << "subtitle-ownership-check.fallback_to_embedded_ok="
              << (fallback_to_embedded_ok ? "true" : "false") << std::endl;
    std::cout << "subtitle-ownership-check.result=" << (pass ? "PASS" : "FAIL") << std::endl;
    return pass;
}

}  // namespace vp::diagnostics