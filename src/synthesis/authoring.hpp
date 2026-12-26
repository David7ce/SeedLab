// Offline LLM authoring layer (D28): optional prompt -> strict seed adapters with validation/repair.
// Never used by the deterministic execution layer (render/benchmark/video/preview).
#pragma once

#include "seed/seed.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace seedlab::synthesis {

struct AuthoringProviderInfo {
    std::string_view id;       // CLI provider id (deepseek | claude | opencode)
    std::string_view model;    // approved model label recorded in provenance
    std::string_view apiModel; // model identifier sent in the provider request
    std::string_view endpoint;
    std::string_view apiKeyEnv;
    std::string_view authHeader;
    std::string_view authScheme;
};

[[nodiscard]] const std::vector<AuthoringProviderInfo>& authoringProviders();
[[nodiscard]] const AuthoringProviderInfo& authoringProvider(std::string_view id);

struct HttpRequest {
    std::string url;
    std::vector<std::pair<std::string, std::string>> headers; // non-secret headers (e.g. Content-Type)
    std::string body;
    std::string apiKeyEnv;
    std::string authHeader;
    std::string authScheme;
};

struct HttpResponse {
    int status = 0;
    std::string body;
};

using HttpTransport = std::function<HttpResponse(const HttpRequest&)>;

// Optional offline transport: runs the `opencode` CLI for the opencode provider, otherwise posts
// through an external `curl` executable, keeping the API key out of
// the command line (header passed via a temporary curl config file that is removed afterwards).
[[nodiscard]] HttpResponse curlTransport(const HttpRequest& request);

struct ChatMessage {
    std::string role;
    std::string content;
};

[[nodiscard]] HttpRequest buildAuthoringRequest(std::string_view providerId,
                                                const std::vector<ChatMessage>& messages);
[[nodiscard]] std::string parseAuthoringResponse(std::string_view providerId, std::string_view responseBody);

// Extract the first balanced JSON object from model text (prose/markdown fences allowed) and perform
// deterministic structural repairs (single { "seed": {...} } wrapper, root provenance field removal).
[[nodiscard]] std::string extractJsonObject(std::string_view text);
[[nodiscard]] std::string normalizeSeedCandidate(std::string_view text);

struct AuthoringProvenance {
    std::string prompt;
    std::string provider;
    std::string model;
    std::string apiModel;
    std::uint32_t seed = 0;
    std::uint32_t variant = 0;
    std::uint32_t attempts = 0;
    bool repaired = false;
    std::string seedId;
};

struct AuthoringRequest {
    std::string prompt;
    std::string provider = "deepseek";
    std::uint32_t seedNumber = 1;
    std::uint32_t variant = 0;
    std::uint32_t maxAttempts = 3;
    // Optional extra system-prompt constraints for a proposer (e.g. only already registered operators).
    // Empty keeps the generic authoring prompt byte-identical.
    std::string proposerInstructions;
};

struct AuthoringResult {
    seed::Seed seed;
    AuthoringProvenance provenance;
};

// Sends the prompt through the provided transport, extracts/validates a strict v12 seed and retries with
// the validation errors as repair feedback until maxAttempts is reached.
[[nodiscard]] AuthoringResult authorSeed(const AuthoringRequest& request, const HttpTransport& transport);
[[nodiscard]] std::string provenanceJson(const AuthoringProvenance& provenance);

} // namespace seedlab::synthesis
