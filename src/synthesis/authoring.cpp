#include "synthesis/authoring.hpp"

#include "core/json.hpp"
#include "synthesis/generate.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

#if !defined(_WIN32)
#include <sys/wait.h>
#endif

namespace seedlab::synthesis {

namespace {

using core::Json;

constexpr double AUTHORING_TEMPERATURE = 0.85;
constexpr int AUTHORING_MAX_TOKENS = 8192;
// Claude counts its thinking against max_tokens, so it needs more room.
constexpr int CLAUDE_MAX_TOKENS = 16000;

std::string joinErrors(const std::vector<std::string>& errors) {
    std::string out;
    for (const std::string& error : errors) {
        if (!out.empty())
            out += "; ";
        out += error;
    }
    return out.empty() ? "unknown validation error" : out;
}

std::string systemPrompt(std::string_view proposerInstructions) {
    const seed::Seed example = generateSeed("volcanic-coast", 1, 0);
    const std::string versionText = std::to_string(seed::VERSION);
    std::string prompt = "You are an offline authoring assistant for SeedLab seeds (D28: authoring is separate from "
           "deterministic execution). Create one concrete procedural-world seed that matches the user's "
           "request.\n"
           "Rules:\n"
           "- Reply with ONLY one complete JSON object (no markdown fences, no commentary).\n"
           "- The object must be a strict SeedLab seed v" + versionText + ": format \"seedlab.seed\", version " +
           versionText + ", "
           "domain \"landscape\", and exactly the field names/structure in the example below.\n"
           "- Do not add unknown fields. Do not wrap the seed in another object or array.\n"
           "- v" + versionText + " requires execution.terrain_cache (boolean): true enables the fast cached terrain path, "
           "false keeps analytic terrain.\n"
           "- Use finite, conservative numbers within the schema ranges. execution.samples is 1..16. "
           "For water.model \"shallow\" the CFL must be <= 0.7. objects require shallow water. "
           "The first world.geometry shape must use combine \"union\". At most 16 world.operations, "
           "12 geometry shapes and 8 objects.\n"
           "- id is a short slug (<=128 chars) and description is <=1024 chars.\n"
           "- Keep the seed self-contained and deterministic; never add code, scripts, URLs or LLM calls.\n"
           "Schema shape example (do not copy its values unless they fit the request):\n" +
           seed::prettyJson(example);
    if (!proposerInstructions.empty()) {
        prompt += "\n\nAdditional proposer constraints:\n";
        prompt += proposerInstructions;
    }
    return prompt;
}

std::string firstUserPrompt(const AuthoringRequest& request) {
    return "Author a new SeedLab v" + std::to_string(seed::VERSION) + " seed for this request:\n" + request.prompt +
           "\n\nAuthoring seed number: " + std::to_string(request.seedNumber) +
           ". Variant: " + std::to_string(request.variant) +
           ". Use the seed number and variant to make this draft distinct while staying faithful to the "
           "request. Return only the JSON seed object.";
}

std::string repairPrompt(const std::vector<std::string>& errors) {
    return "Your previous reply was not a valid SeedLab v" + std::to_string(seed::VERSION) +
           " seed. Validation errors:\n- " + joinErrors(errors) +
           "\nReturn a corrected complete JSON seed object only. Keep the same intent and fix every error.";
}

std::string truncateText(std::string_view text, std::size_t limit) {
    if (text.size() <= limit)
        return std::string(text);
    return std::string(text.substr(0, limit)) + "...";
}

std::string readOptionalFile(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec))
        return {};
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return {};
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

void writeFileOrThrow(const std::filesystem::path& path, std::string_view content) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file)
        throw std::runtime_error("cannot write temporary authoring file '" + path.string() + "'");
    file.write(content.data(), static_cast<std::streamsize>(content.size()));
    file.flush();
    if (!file)
        throw std::runtime_error("cannot write temporary authoring file '" + path.string() + "'");
}

std::string trimWhitespace(std::string text) {
    std::size_t begin = 0;
    while (begin < text.size() && (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\r' ||
                                   text[begin] == '\n'))
        ++begin;
    std::size_t end = text.size();
    while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\r' ||
                           text[end - 1] == '\n'))
        --end;
    return text.substr(begin, end - begin);
}

std::string shellQuote(std::string_view value) {
#if defined(_WIN32)
    std::string out = "\"";
    for (char c : value) {
        if (c == '"')
            out += "\\\"";
        else
            out += c;
    }
    out += "\"";
    return out;
#else
    std::string out = "'";
    for (char c : value) {
        if (c == '\'')
            out += "'\\''";
        else
            out += c;
    }
    out += "'";
    return out;
#endif
}

std::string curlConfigEscape(std::string_view value) {
    std::string out;
    out.reserve(value.size() + 8);
    for (char c : value) {
        if (c == '\r' || c == '\n')
            throw std::runtime_error("authoring HTTP header contains a newline");
        if (c == '\\' || c == '"')
            out += '\\';
        out += c;
    }
    return out;
}

std::filesystem::path makeTempDir() {
    std::error_code ec;
    const std::filesystem::path base = std::filesystem::temp_directory_path(ec);
    if (ec || base.empty())
        throw std::runtime_error("cannot locate the temporary directory for authoring HTTP requests");
    const auto ticks = std::chrono::duration_cast<std::chrono::nanoseconds>(
                           std::chrono::steady_clock::now().time_since_epoch())
                           .count();
    for (int attempt = 0; attempt < 128; ++attempt) {
        const std::filesystem::path candidate =
            base / ("seedlab-authoring-" + std::to_string(ticks) + "-" + std::to_string(attempt));
        std::error_code createEc;
        if (std::filesystem::create_directory(candidate, createEc))
            return candidate;
    }
    throw std::runtime_error("cannot create a temporary directory for the authoring HTTP request");
}

struct ScopedDirectory {
    std::filesystem::path path;
    ~ScopedDirectory() {
        if (path.empty())
            return;
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

} // namespace

const std::vector<AuthoringProviderInfo>& authoringProviders() {
    static const std::vector<AuthoringProviderInfo> list{
        {"deepseek", "DeepSeek V4.1 Flash 1214", "deepseek-flash",
         "https://api.deepseek.com/chat/completions", "DEEPSEEK_API_KEY", "Authorization", "Bearer "},
        {"claude", "Claude Sonnet 5.6", "claude-sonnet-5-6", "https://api.anthropic.com/v1/messages",
         "ANTHROPIC_API_KEY", "x-api-key", ""},
        // Subscription route: no API key, the OpenCode CLI holds its own login (D46).
        {"opencode", "DeepSeek V4.1 Flash 1214", "opencode-go/deepseek-v4.1-flash", "opencode:run", "", "", ""},
    };
    return list;
}

const AuthoringProviderInfo& authoringProvider(std::string_view id) {
    for (const AuthoringProviderInfo& provider : authoringProviders())
        if (provider.id == id)
            return provider;
    std::string known;
    for (const AuthoringProviderInfo& provider : authoringProviders()) {
        if (!known.empty())
            known += ", ";
        known += std::string(provider.id);
    }
    throw std::invalid_argument("unknown authoring provider '" + std::string(id) + "' (approved: " + known + ")");
}

HttpRequest buildAuthoringRequest(std::string_view providerId, const std::vector<ChatMessage>& messages) {
    const AuthoringProviderInfo& info = authoringProvider(providerId);
    HttpRequest request;
    request.url = std::string(info.endpoint);
    request.headers.emplace_back("Content-Type", "application/json");
    request.apiKeyEnv = std::string(info.apiKeyEnv);
    request.authHeader = std::string(info.authHeader);
    request.authScheme = std::string(info.authScheme);

    Json payload = Json::object();
    auto& body = payload.asObject();
    body["model"] = Json(std::string(info.apiModel));
    if (info.id == "claude") {
        // Sonnet rejects sampling parameters (400), so no temperature here.
        body["max_tokens"] = Json(static_cast<double>(CLAUDE_MAX_TOKENS));
        Json outputConfig = Json::object();
        outputConfig.asObject()["effort"] = Json(std::string("medium"));
        body["output_config"] = std::move(outputConfig);
        std::string systemText;
        Json chat = Json::array();
        for (const ChatMessage& message : messages) {
            if (message.role == "system") {
                if (!systemText.empty())
                    systemText += "\n\n";
                systemText += message.content;
                continue;
            }
            Json entry = Json::object();
            entry.asObject()["role"] = Json(message.role);
            entry.asObject()["content"] = Json(message.content);
            chat.asArray().push_back(std::move(entry));
        }
        body["system"] = Json(std::move(systemText));
        body["messages"] = std::move(chat);
        request.headers.emplace_back("anthropic-version", "2023-06-01");
    } else {
        body["max_tokens"] = Json(static_cast<double>(AUTHORING_MAX_TOKENS));
        body["temperature"] = Json(AUTHORING_TEMPERATURE);
        body["stream"] = Json(false);
        Json chat = Json::array();
        for (const ChatMessage& message : messages) {
            Json entry = Json::object();
            entry.asObject()["role"] = Json(message.role);
            entry.asObject()["content"] = Json(message.content);
            chat.asArray().push_back(std::move(entry));
        }
        body["messages"] = std::move(chat);
    }
    request.body = core::dumpJson(payload, false);
    return request;
}

std::string parseAuthoringResponse(std::string_view providerId, std::string_view responseBody) {
    const AuthoringProviderInfo& info = authoringProvider(providerId);
    if (info.id == "opencode") {
        if (trimWhitespace(std::string(responseBody)).empty())
            throw std::runtime_error("OpenCode authoring response is empty");
        return std::string(responseBody);
    }
    const core::JsonParseResult parsed = core::parseJson(responseBody);
    if (!parsed.value || !parsed.value->isObject())
        throw std::runtime_error("authoring provider '" + std::string(info.id) + "' returned a non-JSON response: " +
                                 truncateText(responseBody, 400));
    const Json& root = *parsed.value;
    if (info.id == "claude") {
        const Json* content = root.find("content");
        if (!content || !content->isArray())
            throw std::runtime_error("Claude authoring response is missing the content array: " +
                                     truncateText(responseBody, 400));
        std::string text;
        for (const Json& block : content->asArray()) {
            if (!block.isObject())
                continue;
            const Json* type = block.find("type");
            const Json* blockText = block.find("text");
            if (type && type->isString() && type->asString() == "text" && blockText && blockText->isString())
                text += blockText->asString();
        }
        if (text.empty())
            throw std::runtime_error("Claude authoring response has no text content: " +
                                     truncateText(responseBody, 400));
        return text;
    }
    const Json* choices = root.find("choices");
    if (!choices || !choices->isArray() || choices->asArray().empty())
        throw std::runtime_error("DeepSeek authoring response is missing choices: " +
                                 truncateText(responseBody, 400));
    const Json& first = choices->asArray().front();
    const Json* message = first.isObject() ? first.find("message") : nullptr;
    const Json* content = message && message->isObject() ? message->find("content") : nullptr;
    if (!content || !content->isString())
        throw std::runtime_error("DeepSeek authoring response is missing message.content: " +
                                 truncateText(responseBody, 400));
    return content->asString();
}

std::string extractJsonObject(std::string_view text) {
    std::size_t searchFrom = 0;
    while (searchFrom < text.size()) {
        const std::size_t start = text.find('{', searchFrom);
        if (start == std::string_view::npos)
            return {};
        int depth = 0;
        bool inString = false;
        bool escaped = false;
        for (std::size_t i = start; i < text.size(); ++i) {
            const char c = text[i];
            if (inString) {
                if (escaped) {
                    escaped = false;
                } else if (c == '\\') {
                    escaped = true;
                } else if (c == '"') {
                    inString = false;
                }
                continue;
            }
            if (c == '"') {
                inString = true;
            } else if (c == '{') {
                ++depth;
            } else if (c == '}') {
                --depth;
                if (depth == 0)
                    return std::string(text.substr(start, i - start + 1));
            }
        }
        searchFrom = start + 1;
    }
    return {};
}

std::string normalizeSeedCandidate(std::string_view text) {
    std::string extracted = extractJsonObject(text);
    if (extracted.empty())
        return {};
    const core::JsonParseResult parsed = core::parseJson(extracted);
    if (!parsed.value)
        return extracted;
    Json root = *parsed.value;
    bool changed = false;
    if (root.isArray()) {
        const auto& items = root.asArray();
        if (items.size() == 1 && items.front().isObject()) {
            root = items.front();
            changed = true;
        }
    }
    if (root.isObject()) {
        auto& object = root.asObject();
        const auto seedIt = object.find("seed");
        if (seedIt != object.end() && seedIt->second.isObject() && object.find("format") == object.end()) {
            Json unwrapped = seedIt->second;
            root = std::move(unwrapped);
            changed = true;
        }
    }
    if (root.isObject()) {
        auto& object = root.asObject();
        for (auto it = object.begin(); it != object.end();) {
            if (it->first == "provenance") {
                it = object.erase(it);
                changed = true;
            } else {
                ++it;
            }
        }
    }
    return changed ? core::dumpJson(root, false) : extracted;
}

namespace {

// An agent with every permission denied: the model can only answer with text.
constexpr const char* OPENCODE_CONFIG =
    R"({"agents":{"seedlab-author":{"mode":"primary","description":"text only",)"
    R"("permissions":[{"action":"*","resource":"*","effect":"deny"}]}}})";

void setProcessEnv(const char* name, const std::string* value) {
#if defined(_WIN32)
    _putenv_s(name, value ? value->c_str() : "");
#else
    if (value)
        setenv(name, value->c_str(), 1);
    else
        unsetenv(name);
#endif
}

// The CLI takes one message, so the conversation is flattened and sent on standard input.
std::string conversationText(const std::string& requestBody) {
    const core::JsonParseResult parsed = core::parseJson(requestBody);
    const Json* messages = parsed.value && parsed.value->isObject() ? parsed.value->find("messages") : nullptr;
    if (!messages || !messages->isArray())
        throw std::runtime_error("authoring request has no messages");
    std::string text;
    for (const Json& message : messages->asArray()) {
        const Json* role = message.find("role");
        const Json* content = message.find("content");
        if (role && role->isString() && content && content->isString())
            text += "### " + role->asString() + "\n" + content->asString() + "\n\n";
    }
    return text;
}

HttpResponse opencodeTransport(const HttpRequest& request) {
    const char* override = std::getenv("SEEDLAB_OPENCODE");
    const std::string executable = (override && *override) ? override : "opencode";
    const core::JsonParseResult parsed = core::parseJson(request.body);
    const Json* model = parsed.value && parsed.value->isObject() ? parsed.value->find("model") : nullptr;
    if (!model || !model->isString())
        throw std::runtime_error("authoring request has no model");

    ScopedDirectory tempDir{makeTempDir()};
    const std::filesystem::path promptFile = tempDir.path / "prompt.txt";
    const std::filesystem::path responseFile = tempDir.path / "response.txt";
    const std::filesystem::path errorFile = tempDir.path / "stderr.txt";
    writeFileOrThrow(promptFile, conversationText(request.body));

#if defined(_WIN32)
    const std::string changeDir = "cd /d ";
#else
    const std::string changeDir = "cd ";
#endif
    // --standalone: a running OpenCode service would ignore the permissions variable. Never --auto.
    const std::string command = changeDir + shellQuote(tempDir.path.string()) + " && " + shellQuote(executable) +
                                " run --standalone --archived --agent seedlab-author -m " +
                                shellQuote(model->asString()) + " < " + shellQuote(promptFile.string()) + " > " +
                                shellQuote(responseFile.string()) + " 2> " + shellQuote(errorFile.string());
#if defined(_WIN32)
    const std::string systemCommand = "\"" + command + "\"";
#else
    const std::string& systemCommand = command;
#endif
    const char* previous = std::getenv("OPENCODE_CONFIG_CONTENT");
    const std::string saved = previous ? previous : "";
    const bool hadPrevious = previous != nullptr;
    const std::string config = OPENCODE_CONFIG;
    setProcessEnv("OPENCODE_CONFIG_CONTENT", &config);
    const int rawExit = std::system(systemCommand.c_str());
    setProcessEnv("OPENCODE_CONFIG_CONTENT", hadPrevious ? &saved : nullptr);

    const std::string body = readOptionalFile(responseFile);
    if (rawExit != 0 || trimWhitespace(body).empty())
        throw std::runtime_error("opencode run failed: " +
                                 truncateText(trimWhitespace(readOptionalFile(errorFile)), 600));
    return HttpResponse{200, body};
}

} // namespace

HttpResponse curlTransport(const HttpRequest& request) {
    if (request.url == "opencode:run")
        return opencodeTransport(request);
    const char* curlOverride = std::getenv("SEEDLAB_CURL");
    const std::string curlExecutable = (curlOverride && *curlOverride) ? curlOverride : "curl";
    const char* keyPtr = std::getenv(request.apiKeyEnv.c_str());
    const std::string apiKey = (keyPtr && *keyPtr) ? keyPtr : "";
    if (apiKey.empty())
        throw std::runtime_error("missing API key: set " + request.apiKeyEnv +
                                 " to use the optional LLM authoring adapter");

    ScopedDirectory tempDir{makeTempDir()};
    const std::filesystem::path requestFile = tempDir.path / "request.json";
    const std::filesystem::path responseFile = tempDir.path / "response.json";
    const std::filesystem::path configFile = tempDir.path / "curl.conf";
    const std::filesystem::path statusFile = tempDir.path / "status.txt";
    const std::filesystem::path errorFile = tempDir.path / "stderr.txt";
    writeFileOrThrow(requestFile, request.body);

    std::string config;
    for (const auto& [name, value] : request.headers)
        config += "header = \"" + curlConfigEscape(name + ": " + value) + "\"\n";
    const std::string authValue = request.authScheme + apiKey;
    config += "header = \"" + curlConfigEscape(request.authHeader + ": " + authValue) + "\"\n";
    writeFileOrThrow(configFile, config);
#if !defined(_WIN32)
    std::error_code permEc;
    std::filesystem::permissions(configFile,
                                 std::filesystem::perms::owner_read | std::filesystem::perms::owner_write,
                                 std::filesystem::perm_options::replace, permEc);
#endif

    const std::string command = shellQuote(curlExecutable) +
                                " --silent --show-error --request POST --config " + shellQuote(configFile.string()) +
                                " --data-binary " + shellQuote("@" + requestFile.string()) + " --output " +
                                shellQuote(responseFile.string()) + " --write-out \"%{http_code}\" " +
                                shellQuote(request.url) + " > " + shellQuote(statusFile.string()) + " 2> " +
                                shellQuote(errorFile.string());
#if defined(_WIN32)
    // cmd.exe strips the first/last quote of a /C command; wrap the whole line so quoted paths survive.
    const std::string systemCommand = "\"" + command + "\"";
#else
    const std::string& systemCommand = command;
#endif
    const int rawExit = std::system(systemCommand.c_str());
    int exitCode = rawExit;
#if !defined(_WIN32)
    if (rawExit == -1) {
        exitCode = -1;
    } else if (WIFEXITED(rawExit)) {
        exitCode = WEXITSTATUS(rawExit);
    } else {
        exitCode = 1;
    }
#endif
    const std::string responseBody = readOptionalFile(responseFile);
    const std::string statusText = trimWhitespace(readOptionalFile(statusFile));
    int status = 0;
    if (!statusText.empty()) {
        try {
            status = std::stoi(statusText);
        } catch (const std::exception&) {
            status = 0;
        }
    }
    if (exitCode != 0 || status >= 400) {
        std::string detail = responseBody.empty() ? trimWhitespace(readOptionalFile(errorFile)) : responseBody;
        if (detail.empty())
            detail = "no response body";
        throw std::runtime_error("authoring HTTP request failed (curl exit " + std::to_string(exitCode) +
                                 ", status " + std::to_string(status) + "): " + truncateText(detail, 600));
    }
    return HttpResponse{status, responseBody};
}

AuthoringResult authorSeed(const AuthoringRequest& request, const HttpTransport& transport) {
    if (request.prompt.empty())
        throw std::invalid_argument("authoring prompt must not be empty");
    if (request.maxAttempts == 0 || request.maxAttempts > 16)
        throw std::invalid_argument("authoring attempts must be in [1, 16]");
    const AuthoringProviderInfo& provider = authoringProvider(request.provider);

    std::vector<ChatMessage> conversation;
    conversation.push_back({"system", systemPrompt(request.proposerInstructions)});
    conversation.push_back({"user", firstUserPrompt(request)});

    std::vector<std::string> errors;
    for (std::uint32_t attempt = 1; attempt <= request.maxAttempts; ++attempt) {
        const HttpRequest http = buildAuthoringRequest(provider.id, conversation);
        const HttpResponse response = transport(http);
        const std::string content = parseAuthoringResponse(provider.id, response.body);
        const std::string candidate = normalizeSeedCandidate(content);
        if (candidate.empty()) {
            errors = {"response did not contain a JSON object"};
        } else {
            const seed::LoadResult loaded = seed::loadSeedString(candidate);
            if (loaded.ok()) {
                if (loaded.seed->version != seed::VERSION) {
                    errors = {"seed version must be " + std::to_string(seed::VERSION) + " (got " +
                              std::to_string(loaded.seed->version) + ")"};
                } else {
                    AuthoringResult result;
                    result.seed = *loaded.seed;
                    result.provenance.prompt = request.prompt;
                    result.provenance.provider = std::string(provider.id);
                    result.provenance.model = std::string(provider.model);
                    result.provenance.apiModel = std::string(provider.apiModel);
                    result.provenance.seed = request.seedNumber;
                    result.provenance.variant = request.variant;
                    result.provenance.attempts = attempt;
                    result.provenance.repaired = attempt > 1;
                    result.provenance.seedId = seed::seedId(result.seed);
                    return result;
                }
            } else {
                errors = loaded.errors;
            }
        }
        if (attempt < request.maxAttempts) {
            conversation.push_back({"assistant", content});
            conversation.push_back({"user", repairPrompt(errors)});
        }
    }
    throw std::runtime_error("LLM authoring failed after " + std::to_string(request.maxAttempts) + " attempt(s): " +
                             joinErrors(errors));
}

std::string provenanceJson(const AuthoringProvenance& provenance) {
    Json root = Json::object();
    auto& object = root.asObject();
    object["schema"] = Json(std::string("seedlab.provenance"));
    object["version"] = Json(1.0);
    object["authoring"] = Json(std::string("llm"));
    object["prompt"] = Json(provenance.prompt);
    object["provider"] = Json(provenance.provider);
    object["model"] = Json(provenance.model);
    object["api_model"] = Json(provenance.apiModel);
    object["seed"] = Json(static_cast<double>(provenance.seed));
    object["variant"] = Json(static_cast<double>(provenance.variant));
    object["attempts"] = Json(static_cast<double>(provenance.attempts));
    object["repaired"] = Json(provenance.repaired);
    object["seed_id"] = Json(provenance.seedId);
    return core::dumpJson(root, true) + "\n";
}

} // namespace seedlab::synthesis
