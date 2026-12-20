#include "seed/seed.hpp"

#include "core/hash.hpp"
#include "core/json.hpp"

#include <cmath>
#include <fstream>
#include <limits>
#include <sstream>

namespace seedlab::seed {

namespace {

using core::Json;

constexpr double U32_MAX_D = 4294967295.0;

std::string joinPath(std::string_view base, std::string_view key) {
    return base.empty() ? std::string(key) : std::string(base) + "." + std::string(key);
}

void checkGeometryKeys(const Json::Object& object, int version, std::initializer_list<std::string_view> allowed,
                       std::string_view path, std::vector<std::string>& errors) {
    for (const auto& [key, ignored] : object) {
        bool known = false;
        for (std::string_view candidate : allowed)
            if (candidate == key)
                known = true;
        if (!known && version >= 12 &&
            (key == "rotation" || key == "spin" || key == "orbit_center" || key == "orbit_radius" ||
             key == "orbit_speed" || key == "orbit_phase"))
            known = true;
        if (!known) {
            const std::string where = path.empty() ? key : std::string(path) + "." + key;
            errors.push_back("unknown field '" + where + "'");
        }
    }
}

void checkKeys(const Json::Object& object, std::initializer_list<std::string_view> allowed, std::string_view path,
               std::vector<std::string>& errors) {
    for (const auto& [key, ignored] : object) {
        bool known = false;
        for (std::string_view candidate : allowed)
            if (candidate == key) {
                known = true;
                break;
            }
        if (!known) {
            const std::string where = path.empty() ? key : std::string(path) + "." + key;
            errors.push_back("unknown field '" + where + "'");
        }
    }
}

const Json* requireField(const Json::Object& object, std::string_view key, std::string_view path,
                         std::vector<std::string>& errors) {
    const auto it = object.find(key);
    if (it == object.end()) {
        errors.push_back("missing required field '" + joinPath(path, key) + "'");
        return nullptr;
    }
    return &it->second;
}

void readObject(const Json::Object& parent, std::string_view key, std::string_view path, std::vector<std::string>& errors,
                const Json::Object*& out) {
    out = nullptr;
    const Json* value = requireField(parent, key, path, errors);
    if (!value)
        return;
    if (!value->isObject()) {
        errors.push_back("'" + joinPath(path, key) + "' must be an object");
        return;
    }
    out = &value->asObject();
}

bool readNumber(const Json::Object& object, std::string_view key, std::string_view path, std::vector<std::string>& errors,
                float& out) {
    const Json* value = requireField(object, key, path, errors);
    if (!value)
        return false;
    if (!value->isNumber()) {
        errors.push_back("'" + joinPath(path, key) + "' must be a number");
        return false;
    }
    const double number = value->asNumber();
    if (!std::isfinite(number) || std::fabs(number) > std::numeric_limits<float>::max()) {
        errors.push_back("'" + joinPath(path, key) + "' is out of range");
        return false;
    }
    out = static_cast<float>(number);
    return true;
}

bool readUInt(const Json::Object& object, std::string_view key, std::string_view path, std::vector<std::string>& errors,
              std::uint32_t& out) {
    const Json* value = requireField(object, key, path, errors);
    if (!value)
        return false;
    if (!value->isNumber()) {
        errors.push_back("'" + joinPath(path, key) + "' must be an integer");
        return false;
    }
    const double number = value->asNumber();
    if (!std::isfinite(number) || number < 0.0 || number > U32_MAX_D || std::floor(number) != number) {
        errors.push_back("'" + joinPath(path, key) + "' must be an integer in [0, 4294967295]");
        return false;
    }
    out = static_cast<std::uint32_t>(number);
    return true;
}

bool readInt(const Json::Object& object, std::string_view key, std::string_view path, std::vector<std::string>& errors,
             int& out) {
    const Json* value = requireField(object, key, path, errors);
    if (!value)
        return false;
    if (!value->isNumber()) {
        errors.push_back("'" + joinPath(path, key) + "' must be an integer");
        return false;
    }
    const double number = value->asNumber();
    if (!std::isfinite(number) || number < -2147483648.0 || number > 2147483647.0 || std::floor(number) != number) {
        errors.push_back("'" + joinPath(path, key) + "' must be an integer");
        return false;
    }
    out = static_cast<int>(number);
    return true;
}

bool readBool(const Json::Object& object, std::string_view key, std::string_view path, std::vector<std::string>& errors,
              bool& out) {
    const Json* value = requireField(object, key, path, errors);
    if (!value)
        return false;
    if (!value->isBool()) {
        errors.push_back("'" + joinPath(path, key) + "' must be a boolean");
        return false;
    }
    out = value->asBool();
    return true;
}

bool readString(const Json::Object& object, std::string_view key, std::string_view path, std::vector<std::string>& errors,
                std::string& out, bool required = true) {
    const Json* value = required ? requireField(object, key, path, errors) : [&]() -> const Json* {
        const auto it = object.find(key);
        return it == object.end() ? nullptr : &it->second;
    }();
    if (!value)
        return !required;
    if (!value->isString()) {
        errors.push_back("'" + joinPath(path, key) + "' must be a string");
        return false;
    }
    out = value->asString();
    return true;
}

bool readVec3(const Json::Object& object, std::string_view key, std::string_view path, std::vector<std::string>& errors,
              core::Vec3& out) {
    const Json* value = requireField(object, key, path, errors);
    if (!value)
        return false;
    const std::string full = joinPath(path, key);
    if (!value->isArray() || value->asArray().size() != 3) {
        errors.push_back("'" + full + "' must be an array of three numbers");
        return false;
    }
    const auto& items = value->asArray();
    float components[3]{};
    for (std::size_t i = 0; i < 3; ++i) {
        if (!items[i].isNumber()) {
            errors.push_back("'" + full + "' must contain only numbers");
            return false;
        }
        const double number = items[i].asNumber();
        if (!std::isfinite(number) || std::fabs(number) > std::numeric_limits<float>::max()) {
            errors.push_back("'" + full + "' contains a number out of range");
            return false;
        }
        components[i] = static_cast<float>(number);
    }
    out = {components[0], components[1], components[2]};
    return true;
}

void checkFinite(float value, std::string_view name, std::vector<std::string>& errors) {
    if (!std::isfinite(value))
        errors.push_back(std::string(name) + " must be finite");
}

void checkRange(float value, std::string_view name, float lo, float hi, std::vector<std::string>& errors) {
    if (!std::isfinite(value) || value < lo || value > hi) {
        errors.push_back(std::string(name) + " must be in [" + core::formatFloat(lo) + ", " + core::formatFloat(hi) +
                         "] (got " + core::formatFloat(value) + ")");
    }
}

void checkRangeU(std::uint32_t value, std::string_view name, std::uint32_t lo, std::uint32_t hi,
                 std::vector<std::string>& errors) {
    if (value < lo || value > hi) {
        errors.push_back(std::string(name) + " must be in [" + std::to_string(lo) + ", " + std::to_string(hi) +
                         "] (got " + std::to_string(value) + ")");
    }
}

void checkVec3Range(core::Vec3 v, std::string_view name, float lo, float hi, std::vector<std::string>& errors) {
    checkRange(v.x, std::string(name) + ".x", lo, hi, errors);
    checkRange(v.y, std::string(name) + ".y", lo, hi, errors);
    checkRange(v.z, std::string(name) + ".z", lo, hi, errors);
}

std::string vec3Json(core::Vec3 v) {
    return "[" + core::formatFloat(v.x) + "," + core::formatFloat(v.y) + "," + core::formatFloat(v.z) + "]";
}

std::string quoteString(std::string_view text) { return "\"" + core::escapeJsonString(text) + "\""; }

} // namespace

LoadResult loadSeedString(std::string_view text) {
    LoadResult result;
    const auto parsed = core::parseJson(text);
    if (!parsed.value) {
        result.errors.push_back("JSON parse error: " + parsed.error);
        return result;
    }
    if (!parsed.value->isObject()) {
        result.errors.push_back("seed root must be a JSON object");
        return result;
    }
    const Json::Object& root = parsed.value->asObject();

    Seed s;
    readInt(root, "version", "", result.errors, s.version);
    if (s.version < OLDEST_VERSION || s.version > VERSION) {
        result.errors.push_back("unsupported seed version " + std::to_string(s.version) + " (supported: " +
                                std::to_string(OLDEST_VERSION) + "-" + std::to_string(VERSION) + ")");
        return result;
    }
    if (s.version >= 8)
        checkKeys(root, {"format", "version", "id", "description", "domain", "seed", "resolution", "camera", "sun",
                         "terrain", "atmosphere", "water", "animation", "clouds", "ecosystem", "fields", "objects",
                         "world", "execution"},
                  "", result.errors);
    else if (s.version >= 6)
        checkKeys(root, {"format", "version", "id", "description", "domain", "seed", "resolution", "camera", "sun",
                         "terrain", "atmosphere", "water", "animation", "clouds", "ecosystem", "fields", "objects",
                         "execution"},
                  "", result.errors);
    else if (s.version >= 3)
        checkKeys(root, {"format", "version", "id", "description", "domain", "seed", "resolution", "camera", "sun",
                         "terrain", "atmosphere", "water", "animation", "clouds", "ecosystem", "execution"},
                  "", result.errors);
    else
        checkKeys(root, {"format", "version", "id", "description", "domain", "seed", "resolution", "camera", "sun",
                         "terrain", "atmosphere", "water", "execution"},
                  "", result.errors);
    readString(root, "format", "", result.errors, s.format);
    readString(root, "id", "", result.errors, s.id);
    readString(root, "description", "", result.errors, s.description, false);
    readString(root, "domain", "", result.errors, s.domain);
    readUInt(root, "seed", "", result.errors, s.seed);

    if (const Json::Object* resolution = nullptr; (readObject(root, "resolution", "", result.errors, resolution), resolution)) {
        checkKeys(*resolution, {"width", "height"}, "resolution", result.errors);
        readUInt(*resolution, "width", "resolution", result.errors, s.resolution.width);
        readUInt(*resolution, "height", "resolution", result.errors, s.resolution.height);
    }
    if (const Json::Object* camera = nullptr; (readObject(root, "camera", "", result.errors, camera), camera)) {
        checkKeys(*camera, {"position", "target", "fov_degrees"}, "camera", result.errors);
        readVec3(*camera, "position", "camera", result.errors, s.camera.position);
        readVec3(*camera, "target", "camera", result.errors, s.camera.target);
        readNumber(*camera, "fov_degrees", "camera", result.errors, s.camera.fovDegrees);
    }
    if (const Json::Object* sun = nullptr; (readObject(root, "sun", "", result.errors, sun), sun)) {
        checkKeys(*sun, {"azimuth_degrees", "elevation_degrees", "intensity", "color"}, "sun", result.errors);
        readNumber(*sun, "azimuth_degrees", "sun", result.errors, s.sun.azimuthDegrees);
        readNumber(*sun, "elevation_degrees", "sun", result.errors, s.sun.elevationDegrees);
        readNumber(*sun, "intensity", "sun", result.errors, s.sun.intensity);
        readVec3(*sun, "color", "sun", result.errors, s.sun.color);
    }
    if (const Json::Object* terrain = nullptr; (readObject(root, "terrain", "", result.errors, terrain), terrain)) {
        checkKeys(*terrain, {"octaves", "amplitude", "base_frequency", "lacunarity", "gain", "ridge_mix", "warp"},
                  "terrain", result.errors);
        readUInt(*terrain, "octaves", "terrain", result.errors, s.terrain.octaves);
        readNumber(*terrain, "amplitude", "terrain", result.errors, s.terrain.amplitude);
        readNumber(*terrain, "base_frequency", "terrain", result.errors, s.terrain.baseFrequency);
        readNumber(*terrain, "lacunarity", "terrain", result.errors, s.terrain.lacunarity);
        readNumber(*terrain, "gain", "terrain", result.errors, s.terrain.gain);
        readNumber(*terrain, "ridge_mix", "terrain", result.errors, s.terrain.ridgeMix);
        readNumber(*terrain, "warp", "terrain", result.errors, s.terrain.warp);
    }
    if (const Json::Object* atmosphere = nullptr;
        (readObject(root, "atmosphere", "", result.errors, atmosphere), atmosphere)) {
        checkKeys(*atmosphere, {"fog_density", "fog_height_falloff", "ambient", "exposure", "sky_zenith", "sky_horizon"},
                  "atmosphere", result.errors);
        readNumber(*atmosphere, "fog_density", "atmosphere", result.errors, s.atmosphere.fogDensity);
        readNumber(*atmosphere, "fog_height_falloff", "atmosphere", result.errors, s.atmosphere.fogHeightFalloff);
        readNumber(*atmosphere, "ambient", "atmosphere", result.errors, s.atmosphere.ambient);
        readNumber(*atmosphere, "exposure", "atmosphere", result.errors, s.atmosphere.exposure);
        readVec3(*atmosphere, "sky_zenith", "atmosphere", result.errors, s.atmosphere.skyZenith);
        readVec3(*atmosphere, "sky_horizon", "atmosphere", result.errors, s.atmosphere.skyHorizon);
    }
    if (const Json::Object* water = nullptr; (readObject(root, "water", "", result.errors, water), water)) {
        if (s.version >= 4) {
            const bool allowShallow = s.version >= 5;
            if (s.version >= 11)
                checkKeys(*water, {"enabled", "level", "model", "spectral", "shallow", "optics", "erosion"},
                          "water", result.errors);
            else if (s.version >= 7)
                checkKeys(*water, {"enabled", "level", "model", "spectral", "shallow", "optics"}, "water",
                          result.errors);
            else if (allowShallow)
                checkKeys(*water, {"enabled", "level", "model", "spectral", "shallow"}, "water", result.errors);
            else
                checkKeys(*water, {"enabled", "level", "model", "spectral"}, "water", result.errors);
            readBool(*water, "enabled", "water", result.errors, s.water.enabled);
            readNumber(*water, "level", "water", result.errors, s.water.level);
            readString(*water, "model", "water", result.errors, s.water.model);
            if (const Json::Object* spectral = nullptr;
                (readObject(*water, "spectral", "water", result.errors, spectral), spectral)) {
                checkKeys(*spectral, {"waves", "amplitude", "wavelength_min", "wavelength_max",
                                      "wind_direction_degrees", "spread_degrees", "depth"},
                          "water.spectral", result.errors);
                readUInt(*spectral, "waves", "water.spectral", result.errors, s.water.spectral.waves);
                readNumber(*spectral, "amplitude", "water.spectral", result.errors, s.water.spectral.amplitude);
                readNumber(*spectral, "wavelength_min", "water.spectral", result.errors,
                           s.water.spectral.wavelengthMin);
                readNumber(*spectral, "wavelength_max", "water.spectral", result.errors,
                           s.water.spectral.wavelengthMax);
                readNumber(*spectral, "wind_direction_degrees", "water.spectral", result.errors,
                           s.water.spectral.windDirectionDegrees);
                readNumber(*spectral, "spread_degrees", "water.spectral", result.errors,
                           s.water.spectral.spreadDegrees);
                readNumber(*spectral, "depth", "water.spectral", result.errors, s.water.spectral.depth);
            }
            if (allowShallow && s.water.model == "shallow") {
                if (const Json::Object* shallow = nullptr;
                    (readObject(*water, "shallow", "water", result.errors, shallow), shallow)) {
                    checkKeys(*shallow, {"grid", "domain_size", "center_x", "center_z", "dt", "depth",
                                         "initial_amplitude", "damping", "boundary"},
                              "water.shallow", result.errors);
                    readUInt(*shallow, "grid", "water.shallow", result.errors, s.water.shallow.grid);
                    readNumber(*shallow, "domain_size", "water.shallow", result.errors,
                               s.water.shallow.domainSize);
                    readNumber(*shallow, "center_x", "water.shallow", result.errors, s.water.shallow.centerX);
                    readNumber(*shallow, "center_z", "water.shallow", result.errors, s.water.shallow.centerZ);
                    readNumber(*shallow, "dt", "water.shallow", result.errors, s.water.shallow.dt);
                    readNumber(*shallow, "depth", "water.shallow", result.errors, s.water.shallow.depth);
                    readNumber(*shallow, "initial_amplitude", "water.shallow", result.errors,
                               s.water.shallow.initialAmplitude);
                    readNumber(*shallow, "damping", "water.shallow", result.errors, s.water.shallow.damping);
                    readString(*shallow, "boundary", "water.shallow", result.errors, s.water.shallow.boundary);
                }
            } else if (allowShallow && water->find("shallow") != water->end()) {
                result.errors.push_back("'water.shallow' is only allowed when water.model is 'shallow'");
            }
            if (s.version >= 7) {
                if (const Json::Object* optics = nullptr;
                    (readObject(*water, "optics", "water", result.errors, optics), optics)) {
                    checkKeys(*optics, {"enabled", "absorption", "ior", "fresnel"}, "water.optics", result.errors);
                    readBool(*optics, "enabled", "water.optics", result.errors, s.water.optics.enabled);
                    readVec3(*optics, "absorption", "water.optics", result.errors, s.water.optics.absorption);
                    readNumber(*optics, "ior", "water.optics", result.errors, s.water.optics.ior);
                    readNumber(*optics, "fresnel", "water.optics", result.errors, s.water.optics.fresnel);
                }
            }
            if (s.version >= 11) {
                if (const Json::Object* erosion = nullptr;
                    (readObject(*water, "erosion", "water", result.errors, erosion), erosion)) {
                    checkKeys(*erosion, {"enabled", "capacity", "erode_rate", "deposit_rate", "max_delta"},
                              "water.erosion", result.errors);
                    readBool(*erosion, "enabled", "water.erosion", result.errors, s.water.erosion.enabled);
                    readNumber(*erosion, "capacity", "water.erosion", result.errors, s.water.erosion.capacity);
                    readNumber(*erosion, "erode_rate", "water.erosion", result.errors, s.water.erosion.erodeRate);
                    readNumber(*erosion, "deposit_rate", "water.erosion", result.errors,
                               s.water.erosion.depositRate);
                    readNumber(*erosion, "max_delta", "water.erosion", result.errors, s.water.erosion.maxDelta);
                }
                if (s.water.erosion.enabled && s.water.model != "shallow")
                    result.errors.push_back("'water.erosion.enabled' requires water.model 'shallow'");
            }
        } else {
            checkKeys(*water, {"enabled", "level"}, "water", result.errors);
            readBool(*water, "enabled", "water", result.errors, s.water.enabled);
            readNumber(*water, "level", "water", result.errors, s.water.level);
            s.water.model = "flat";
        }
    }
    if (s.version >= 3) {
        if (const Json::Object* animation = nullptr;
            (readObject(root, "animation", "", result.errors, animation), animation)) {
            checkKeys(*animation, {"duration_seconds", "fps", "camera_orbit_degrees", "camera_orbit_period",
                                   "water_speed"},
                      "animation", result.errors);
            readNumber(*animation, "duration_seconds", "animation", result.errors, s.animation.durationSeconds);
            readUInt(*animation, "fps", "animation", result.errors, s.animation.fps);
            readNumber(*animation, "camera_orbit_degrees", "animation", result.errors,
                       s.animation.cameraOrbitDegrees);
            readNumber(*animation, "camera_orbit_period", "animation", result.errors, s.animation.cameraOrbitPeriod);
            readNumber(*animation, "water_speed", "animation", result.errors, s.animation.waterSpeed);
        }
        if (const Json::Object* clouds = nullptr; (readObject(root, "clouds", "", result.errors, clouds), clouds)) {
            checkKeys(*clouds, {"enabled", "coverage", "scale", "speed", "height", "opacity"}, "clouds",
                      result.errors);
            readBool(*clouds, "enabled", "clouds", result.errors, s.clouds.enabled);
            readNumber(*clouds, "coverage", "clouds", result.errors, s.clouds.coverage);
            readNumber(*clouds, "scale", "clouds", result.errors, s.clouds.scale);
            readNumber(*clouds, "speed", "clouds", result.errors, s.clouds.speed);
            readNumber(*clouds, "height", "clouds", result.errors, s.clouds.height);
            readNumber(*clouds, "opacity", "clouds", result.errors, s.clouds.opacity);
        }
        if (const Json::Object* ecosystem = nullptr;
            (readObject(root, "ecosystem", "", result.errors, ecosystem), ecosystem)) {
            checkKeys(*ecosystem, {"type"}, "ecosystem", result.errors);
            readString(*ecosystem, "type", "ecosystem", result.errors, s.ecosystem.type);
        }
    }
    if (s.version >= 6) {
        if (const Json::Object* fields = nullptr;
            (readObject(root, "fields", "", result.errors, fields), fields)) {
            checkKeys(*fields, {"gravity", "wind", "wind_gust", "wind_period", "electric", "magnetic",
                                "object_drag", "water_wind_coupling", "water_electric_coupling"},
                      "fields", result.errors);
            readNumber(*fields, "gravity", "fields", result.errors, s.fields.gravity);
            readVec3(*fields, "wind", "fields", result.errors, s.fields.wind);
            readNumber(*fields, "wind_gust", "fields", result.errors, s.fields.windGust);
            readNumber(*fields, "wind_period", "fields", result.errors, s.fields.windPeriod);
            readVec3(*fields, "electric", "fields", result.errors, s.fields.electric);
            readVec3(*fields, "magnetic", "fields", result.errors, s.fields.magnetic);
            readNumber(*fields, "object_drag", "fields", result.errors, s.fields.objectDrag);
            readNumber(*fields, "water_wind_coupling", "fields", result.errors, s.fields.waterWindCoupling);
            readNumber(*fields, "water_electric_coupling", "fields", result.errors, s.fields.waterElectricCoupling);
        }
        if (const Json* objs = requireField(root, "objects", "", result.errors)) {
            if (!objs->isArray()) {
                result.errors.push_back("'objects' must be an array");
            } else if (objs->asArray().size() > MAX_OBJECTS) {
                result.errors.push_back("'objects' must contain at most " + std::to_string(MAX_OBJECTS) + " items");
            } else {
                for (std::size_t i = 0; i < objs->asArray().size(); ++i) {
                    const std::string path = "objects[" + std::to_string(i) + "]";
                    if (!objs->asArray()[i].isObject()) {
                        result.errors.push_back("'" + path + "' must be an object");
                        continue;
                    }
                    const Json::Object& item = objs->asArray()[i].asObject();
                    checkKeys(item, {"position", "velocity", "radius", "mass", "charge"}, path, result.errors);
                    ChargedObjectParams object;
                    readVec3(item, "position", path, result.errors, object.position);
                    readVec3(item, "velocity", path, result.errors, object.velocity);
                    readNumber(item, "radius", path, result.errors, object.radius);
                    readNumber(item, "mass", path, result.errors, object.mass);
                    readNumber(item, "charge", path, result.errors, object.charge);
                    s.objects.push_back(object);
                }
            }
        }
    }
    if (s.version >= 8) {
        if (const Json::Object* world = nullptr; (readObject(root, "world", "", result.errors, world), world)) {
            if (s.version >= 9)
                checkKeys(*world, {"operations", "geometry"}, "world", result.errors);
            else
                checkKeys(*world, {"operations"}, "world", result.errors);
            if (const Json* ops = requireField(*world, "operations", "world", result.errors)) {
                if (!ops->isArray()) {
                    result.errors.push_back("'world.operations' must be an array");
                } else if (ops->asArray().size() > MAX_WORLD_OPS) {
                    result.errors.push_back("'world.operations' must contain at most " +
                                            std::to_string(MAX_WORLD_OPS) + " items");
                } else {
                    for (std::size_t i = 0; i < ops->asArray().size(); ++i) {
                        const std::string path = "world.operations[" + std::to_string(i) + "]";
                        if (!ops->asArray()[i].isObject()) {
                            result.errors.push_back("'" + path + "' must be an object");
                            continue;
                        }
                        const Json::Object& item = ops->asArray()[i].asObject();
                        std::string opName;
                        readString(item, "op", path, result.errors, opName);
                        WorldOp op;
                        if (opName == "terrain.valley" || opName == "hydrology.river") {
                            const bool river = opName == "hydrology.river";
                            op.kind = river ? WorldOpKind::HydrologyRiver : WorldOpKind::TerrainValley;
                            if (river)
                                checkKeys(item, {"op", "center_x", "width", "depth", "meander", "wavelength", "wetness"},
                                          path, result.errors);
                            else
                                checkKeys(item, {"op", "center_x", "width", "depth", "meander", "wavelength"}, path,
                                          result.errors);
                            readNumber(item, "center_x", path, result.errors, op.centerX);
                            readNumber(item, "width", path, result.errors, op.width);
                            readNumber(item, "depth", path, result.errors, op.depth);
                            readNumber(item, "meander", path, result.errors, op.meander);
                            readNumber(item, "wavelength", path, result.errors, op.wavelength);
                            if (river)
                                readNumber(item, "wetness", path, result.errors, op.wetness);
                        } else if (opName == "terrain.volcano") {
                            op.kind = WorldOpKind::TerrainVolcano;
                            checkKeys(item, {"op", "center_x", "center_z", "height", "radius", "crater_radius",
                                             "crater_depth"},
                                      path, result.errors);
                            readNumber(item, "center_x", path, result.errors, op.centerX);
                            readNumber(item, "center_z", path, result.errors, op.centerZ);
                            readNumber(item, "height", path, result.errors, op.height);
                            readNumber(item, "radius", path, result.errors, op.radius);
                            readNumber(item, "crater_radius", path, result.errors, op.craterRadius);
                            readNumber(item, "crater_depth", path, result.errors, op.craterDepth);
                        } else if (opName == "material.snow" || opName == "material.glacier") {
                            op.kind = opName == "material.snow" ? WorldOpKind::MaterialSnow
                                                                : WorldOpKind::MaterialGlacier;
                            checkKeys(item, {"op", "min_height", "max_height", "slope_max", "blend"}, path,
                                      result.errors);
                            readNumber(item, "min_height", path, result.errors, op.minHeight);
                            readNumber(item, "max_height", path, result.errors, op.maxHeight);
                            readNumber(item, "slope_max", path, result.errors, op.slopeMax);
                            readNumber(item, "blend", path, result.errors, op.blend);
                        } else if (opName == "weather.clouds") {
                            op.kind = WorldOpKind::WeatherClouds;
                            checkKeys(item, {"op", "coverage", "opacity", "darkness", "scale", "speed", "height"},
                                      path, result.errors);
                            readNumber(item, "coverage", path, result.errors, op.coverage);
                            readNumber(item, "opacity", path, result.errors, op.opacity);
                            readNumber(item, "darkness", path, result.errors, op.darkness);
                            readNumber(item, "scale", path, result.errors, op.scale);
                            readNumber(item, "speed", path, result.errors, op.speed);
                            readNumber(item, "height", path, result.errors, op.cloudHeight);
                        } else if (opName == "weather.precipitation") {
                            op.kind = WorldOpKind::WeatherPrecipitation;
                            checkKeys(item, {"op", "kind", "intensity", "rate", "slant", "speed"}, path,
                                      result.errors);
                            std::string kind;
                            readString(item, "kind", path, result.errors, kind);
                            if (kind == "rain")
                                op.precipKind = 1;
                            else if (kind == "hail")
                                op.precipKind = 2;
                            else if (kind == "snow")
                                op.precipKind = 3;
                            else
                                result.errors.push_back("'" + path + ".kind' must be 'rain', 'hail' or 'snow'");
                            readNumber(item, "intensity", path, result.errors, op.intensity);
                            readNumber(item, "rate", path, result.errors, op.rate);
                            readNumber(item, "slant", path, result.errors, op.slant);
                            readNumber(item, "speed", path, result.errors, op.fallSpeed);
                        } else if (s.version >= 10 && opName == "terrain.cave") {
                            op.kind = WorldOpKind::TerrainCave;
                            checkKeys(item, {"op", "center_x", "center_y", "center_z", "radius_x", "radius_y",
                                             "radius_z"},
                                      path, result.errors);
                            readNumber(item, "center_x", path, result.errors, op.centerX);
                            readNumber(item, "center_y", path, result.errors, op.centerY);
                            readNumber(item, "center_z", path, result.errors, op.centerZ);
                            readNumber(item, "radius_x", path, result.errors, op.radiusX);
                            readNumber(item, "radius_y", path, result.errors, op.radiusY);
                            readNumber(item, "radius_z", path, result.errors, op.radiusZ);
                        } else if (s.version >= 10 && opName == "flora.forest") {
                            op.kind = WorldOpKind::FloraForest;
                            checkKeys(item, {"op", "center_x", "center_z", "radius", "density", "min_height",
                                             "max_height", "scale", "blend"},
                                      path, result.errors);
                            readNumber(item, "center_x", path, result.errors, op.centerX);
                            readNumber(item, "center_z", path, result.errors, op.centerZ);
                            readNumber(item, "radius", path, result.errors, op.radius);
                            readNumber(item, "density", path, result.errors, op.density);
                            readNumber(item, "min_height", path, result.errors, op.minHeight);
                            readNumber(item, "max_height", path, result.errors, op.maxHeight);
                            readNumber(item, "scale", path, result.errors, op.canopyScale);
                            readNumber(item, "blend", path, result.errors, op.blend);
                        } else if (s.version >= 10 && opName == "material.lava") {
                            op.kind = WorldOpKind::MaterialLava;
                            checkKeys(item, {"op", "center_x", "center_z", "radius", "inner_radius", "intensity"},
                                      path, result.errors);
                            readNumber(item, "center_x", path, result.errors, op.centerX);
                            readNumber(item, "center_z", path, result.errors, op.centerZ);
                            readNumber(item, "radius", path, result.errors, op.radius);
                            readNumber(item, "inner_radius", path, result.errors, op.innerRadius);
                            readNumber(item, "intensity", path, result.errors, op.intensity);
                        } else if (s.version >= 10 && opName == "weather.eruption") {
                            op.kind = WorldOpKind::WeatherEruption;
                            checkKeys(item, {"op", "center_x", "center_z", "base_y", "radius", "height", "intensity"},
                                      path, result.errors);
                            readNumber(item, "center_x", path, result.errors, op.centerX);
                            readNumber(item, "center_z", path, result.errors, op.centerZ);
                            readNumber(item, "base_y", path, result.errors, op.centerY);
                            readNumber(item, "radius", path, result.errors, op.radius);
                            readNumber(item, "height", path, result.errors, op.height);
                            readNumber(item, "intensity", path, result.errors, op.intensity);
                        } else {
                            result.errors.push_back("'" + path + ".op' unknown world operation '" + opName + "'");
                            continue;
                        }
                        s.world.operations.push_back(op);
                    }
                }
            }
            if (s.version >= 9) {
                if (const Json* shapes = requireField(*world, "geometry", "world", result.errors)) {
                    if (!shapes->isArray()) {
                        result.errors.push_back("'world.geometry' must be an array");
                    } else if (shapes->asArray().size() > MAX_GEOMETRY) {
                        result.errors.push_back("'world.geometry' must contain at most " +
                                                std::to_string(MAX_GEOMETRY) + " items");
                    } else {
                        for (std::size_t i = 0; i < shapes->asArray().size(); ++i) {
                            const std::string path = "world.geometry[" + std::to_string(i) + "]";
                            if (!shapes->asArray()[i].isObject()) {
                                result.errors.push_back("'" + path + "' must be an object");
                                continue;
                            }
                            const Json::Object& item = shapes->asArray()[i].asObject();
                            GeomShape shape;
                            std::string opName;
                            std::string combineName;
                            readString(item, "op", path, result.errors, opName);
                            readString(item, "combine", path, result.errors, combineName);
                            if (combineName == "union")
                                shape.combine = GeomCombine::Union;
                            else if (combineName == "subtract")
                                shape.combine = GeomCombine::Subtract;
                            else if (combineName == "intersect")
                                shape.combine = GeomCombine::Intersect;
                            else
                                result.errors.push_back("'" + path + ".combine' must be 'union', 'subtract' or "
                                                        "'intersect'");
                            readVec3(item, "center", path, result.errors, shape.center);
                            if (opName == "geom.sphere") {
                                shape.kind = GeomKind::Sphere;
                                checkGeometryKeys(item, s.version, {"op", "combine", "center", "radius"}, path, result.errors);
                                readNumber(item, "radius", path, result.errors, shape.radius);
                            } else if (opName == "geom.ellipsoid") {
                                shape.kind = GeomKind::Ellipsoid;
                                checkGeometryKeys(item, s.version, {"op", "combine", "center", "radii"}, path, result.errors);
                                readVec3(item, "radii", path, result.errors, shape.radii);
                            } else if (opName == "geom.box") {
                                shape.kind = GeomKind::Box;
                                checkGeometryKeys(item, s.version, {"op", "combine", "center", "size"}, path, result.errors);
                                readVec3(item, "size", path, result.errors, shape.size);
                            } else if (opName == "geom.prism" || opName == "geom.pyramid" ||
                                       opName == "geom.polygon") {
                                if (opName == "geom.prism") {
                                    shape.kind = GeomKind::Prism;
                                    checkGeometryKeys(item, s.version, {"op", "combine", "center", "sides", "radius", "top_radius",
                                                     "height"},
                                              path, result.errors);
                                    readNumber(item, "top_radius", path, result.errors, shape.topRadius);
                                    readNumber(item, "height", path, result.errors, shape.height);
                                } else if (opName == "geom.pyramid") {
                                    shape.kind = GeomKind::Pyramid;
                                    checkGeometryKeys(item, s.version, {"op", "combine", "center", "sides", "radius", "height"}, path,
                                              result.errors);
                                    shape.topRadius = 0.0f;
                                    readNumber(item, "height", path, result.errors, shape.height);
                                } else {
                                    shape.kind = GeomKind::Polygon;
                                    checkGeometryKeys(item, s.version, {"op", "combine", "center", "sides", "radius", "thickness"},
                                              path, result.errors);
                                    readNumber(item, "thickness", path, result.errors, shape.thickness);
                                    shape.topRadius = shape.radius;
                                    shape.height = shape.thickness;
                                }
                                readUInt(item, "sides", path, result.errors, shape.sides);
                                readNumber(item, "radius", path, result.errors, shape.radius);
                            } else if (opName == "geom.torus") {
                                shape.kind = GeomKind::Torus;
                                checkGeometryKeys(item, s.version, {"op", "combine", "center", "major_radius", "minor_radius"}, path,
                                          result.errors);
                                readNumber(item, "major_radius", path, result.errors, shape.majorRadius);
                                readNumber(item, "minor_radius", path, result.errors, shape.minorRadius);
                            } else if (opName == "geom.capsule") {
                                shape.kind = GeomKind::Capsule;
                                checkGeometryKeys(item, s.version, {"op", "combine", "center", "radius", "height"}, path, result.errors);
                                readNumber(item, "radius", path, result.errors, shape.radius);
                                readNumber(item, "height", path, result.errors, shape.height);
                            } else if (opName == "geom.hyperboloid") {
                                shape.kind = GeomKind::Hyperboloid;
                                checkGeometryKeys(item, s.version, {"op", "combine", "center", "radius", "top_radius", "height"}, path,
                                          result.errors);
                                readNumber(item, "radius", path, result.errors, shape.radius);
                                readNumber(item, "top_radius", path, result.errors, shape.topRadius);
                                readNumber(item, "height", path, result.errors, shape.height);
                            } else if (opName == "geom.tetrahedron" || opName == "geom.octahedron" ||
                                       opName == "geom.dodecahedron" || opName == "geom.icosahedron") {
                                shape.kind = opName == "geom.tetrahedron"
                                                 ? GeomKind::Tetrahedron
                                                 : (opName == "geom.octahedron"
                                                        ? GeomKind::Octahedron
                                                        : (opName == "geom.dodecahedron" ? GeomKind::Dodecahedron
                                                                                         : GeomKind::Icosahedron));
                                checkGeometryKeys(item, s.version, {"op", "combine", "center", "radius"}, path, result.errors);
                                readNumber(item, "radius", path, result.errors, shape.radius);
                            } else {
                                result.errors.push_back("'" + path + ".op' unknown geometry operation '" + opName +
                                                        "'");
                                continue;
                            }
                            if (s.version >= 12) {
                                if (item.find("rotation") != item.end())
                                    readVec3(item, "rotation", path, result.errors, shape.rotation);
                                if (item.find("spin") != item.end())
                                    readVec3(item, "spin", path, result.errors, shape.spin);
                                if (item.find("orbit_center") != item.end())
                                    readVec3(item, "orbit_center", path, result.errors, shape.orbitCenter);
                                if (item.find("orbit_radius") != item.end())
                                    readNumber(item, "orbit_radius", path, result.errors, shape.orbitRadius);
                                if (item.find("orbit_speed") != item.end())
                                    readNumber(item, "orbit_speed", path, result.errors, shape.orbitSpeed);
                                if (item.find("orbit_phase") != item.end())
                                    readNumber(item, "orbit_phase", path, result.errors, shape.orbitPhase);
                                if (shape.orbitRadius < 0.0f || shape.orbitRadius > 500.0f)
                                    result.errors.push_back("'" + path + ".orbit_radius' must be in [0, 500]");
                                if (std::fabs(shape.orbitSpeed) > 720.0f)
                                    result.errors.push_back("'" + path + ".orbit_speed' must be in [-720, 720]");
                            }
                            s.world.geometry.push_back(shape);
                        }
                    }
                }
            }
        }
    }
    if (const Json::Object* execution = nullptr; (readObject(root, "execution", "", result.errors, execution), execution)) {
        if (s.version == OLDEST_VERSION) {
            // v1 had no execution.samples: load at one sample per pixel to preserve its result.
            checkKeys(*execution, {"backend", "max_steps", "shadow_steps", "render_scale"}, "execution",
                      result.errors);
            s.execution.samples = 1;
        } else if (s.version >= 13) {
            checkKeys(*execution,
                      {"backend", "max_steps", "shadow_steps", "render_scale", "samples", "terrain_cache"},
                      "execution", result.errors);
            readUInt(*execution, "samples", "execution", result.errors, s.execution.samples);
            readBool(*execution, "terrain_cache", "execution", result.errors, s.execution.terrainCache);
        } else {
            checkKeys(*execution, {"backend", "max_steps", "shadow_steps", "render_scale", "samples"}, "execution",
                      result.errors);
            readUInt(*execution, "samples", "execution", result.errors, s.execution.samples);
        }
        readString(*execution, "backend", "execution", result.errors, s.execution.backend);
        readUInt(*execution, "max_steps", "execution", result.errors, s.execution.maxSteps);
        readUInt(*execution, "shadow_steps", "execution", result.errors, s.execution.shadowSteps);
        readNumber(*execution, "render_scale", "execution", result.errors, s.execution.renderScale);
    }

    if (!result.errors.empty())
        return result;

    const ValidationResult validation = validateSeed(s);
    if (!validation.ok()) {
        result.errors = validation.errors;
        return result;
    }
    result.seed = std::move(s);
    return result;
}

LoadResult loadSeedFile(const std::filesystem::path& path) {
    LoadResult result;
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        result.errors.push_back("cannot open seed file '" + path.string() + "'");
        return result;
    }
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return loadSeedString(buffer.str());
}

ValidationResult validateSeed(const Seed& s) {
    ValidationResult result;
    auto& errors = result.errors;

    if (s.format != FORMAT)
        errors.push_back("format must be '" + std::string(FORMAT) + "' (got '" + s.format + "')");
    if (s.version < OLDEST_VERSION || s.version > VERSION)
        errors.push_back("unsupported seed version " + std::to_string(s.version) + " (supported: " +
                         std::to_string(OLDEST_VERSION) + "-" + std::to_string(VERSION) + ")");
    if (s.id.empty() || s.id.size() > 128)
        errors.push_back("id must be a non-empty string of at most 128 characters");
    if (s.description.size() > 1024)
        errors.push_back("description must be at most 1024 characters");
    if (s.domain != DOMAIN_LANDSCAPE)
        errors.push_back("unsupported domain '" + s.domain + "' (supported: " + std::string(DOMAIN_LANDSCAPE) + ")");

    checkRangeU(s.resolution.width, "resolution.width", 16, 16384, errors);
    checkRangeU(s.resolution.height, "resolution.height", 16, 16384, errors);

    checkFinite(s.camera.position.x, "camera.position.x", errors);
    checkFinite(s.camera.position.y, "camera.position.y", errors);
    checkFinite(s.camera.position.z, "camera.position.z", errors);
    checkFinite(s.camera.target.x, "camera.target.x", errors);
    checkFinite(s.camera.target.y, "camera.target.y", errors);
    checkFinite(s.camera.target.z, "camera.target.z", errors);
    checkRange(s.camera.fovDegrees, "camera.fov_degrees", 10.0f, 120.0f, errors);
    if (core::length(s.camera.target - s.camera.position) < 1e-3f)
        errors.push_back("camera.target must differ from camera.position");

    checkFinite(s.sun.azimuthDegrees, "sun.azimuth_degrees", errors);
    checkRange(s.sun.elevationDegrees, "sun.elevation_degrees", -10.0f, 90.0f, errors);
    checkRange(s.sun.intensity, "sun.intensity", 0.0f, 20.0f, errors);
    checkVec3Range(s.sun.color, "sun.color", 0.0f, 10.0f, errors);

    checkRangeU(s.terrain.octaves, "terrain.octaves", 1, 10, errors);
    checkRange(s.terrain.amplitude, "terrain.amplitude", 0.1f, 500.0f, errors);
    checkRange(s.terrain.baseFrequency, "terrain.base_frequency", 0.0001f, 1.0f, errors);
    checkRange(s.terrain.lacunarity, "terrain.lacunarity", 1.1f, 4.0f, errors);
    checkRange(s.terrain.gain, "terrain.gain", 0.1f, 0.95f, errors);
    checkRange(s.terrain.ridgeMix, "terrain.ridge_mix", 0.0f, 1.0f, errors);
    checkRange(s.terrain.warp, "terrain.warp", 0.0f, 2.0f, errors);

    checkRange(s.atmosphere.fogDensity, "atmosphere.fog_density", 0.0f, 0.2f, errors);
    checkRange(s.atmosphere.fogHeightFalloff, "atmosphere.fog_height_falloff", 0.0f, 1.0f, errors);
    checkRange(s.atmosphere.ambient, "atmosphere.ambient", 0.0f, 2.0f, errors);
    checkRange(s.atmosphere.exposure, "atmosphere.exposure", 0.05f, 10.0f, errors);
    checkVec3Range(s.atmosphere.skyZenith, "atmosphere.sky_zenith", 0.0f, 10.0f, errors);
    checkVec3Range(s.atmosphere.skyHorizon, "atmosphere.sky_horizon", 0.0f, 10.0f, errors);

    checkRange(s.water.level, "water.level", -100.0f, 100.0f, errors);

    if (s.execution.backend != "gpu" && s.execution.backend != "cpu")
        errors.push_back("execution.backend must be 'gpu' or 'cpu' (got '" + s.execution.backend + "')");
    checkRangeU(s.execution.maxSteps, "execution.max_steps", 8, 1024, errors);
    checkRangeU(s.execution.shadowSteps, "execution.shadow_steps", 0, 128, errors);
    checkRange(s.execution.renderScale, "execution.render_scale", 0.25f, 2.0f, errors);
    if (s.version >= 2)
        checkRangeU(s.execution.samples, "execution.samples", 1, 16, errors);

    if (s.version >= 3) {
        checkRange(s.animation.durationSeconds, "animation.duration_seconds", 0.05f, 600.0f, errors);
        checkRangeU(s.animation.fps, "animation.fps", 1, 120, errors);
        checkRange(s.animation.cameraOrbitDegrees, "animation.camera_orbit_degrees", 0.0f, 90.0f, errors);
        checkRange(s.animation.cameraOrbitPeriod, "animation.camera_orbit_period", 0.5f, 600.0f, errors);
        checkRange(s.animation.waterSpeed, "animation.water_speed", 0.0f, 5.0f, errors);

        checkRange(s.clouds.coverage, "clouds.coverage", 0.0f, 1.0f, errors);
        checkRange(s.clouds.scale, "clouds.scale", 0.00005f, 0.2f, errors);
        checkRange(s.clouds.speed, "clouds.speed", 0.0f, 5.0f, errors);
        checkRange(s.clouds.height, "clouds.height", 1.0f, 1000.0f, errors);
        checkRange(s.clouds.opacity, "clouds.opacity", 0.0f, 1.0f, errors);

        if (s.ecosystem.type != "auto" && s.ecosystem.type != "alpine" && s.ecosystem.type != "tropical" &&
            s.ecosystem.type != "temperate" && s.ecosystem.type != "volcanic")
            errors.push_back("ecosystem.type must be one of auto, alpine, tropical, temperate, volcanic (got '" +
                             s.ecosystem.type + "')");
    }

    if (s.version >= 4) {
        const auto& water = s.water;
        if (water.model != "flat" && water.model != "spectral" &&
            !(s.version >= 5 && water.model == "shallow"))
            errors.push_back("water.model must be 'flat' or 'spectral'" +
                             std::string(s.version >= 5 ? " or 'shallow'" : "") + " (got '" + water.model + "')");
        const auto& spectral = water.spectral;
        checkRangeU(spectral.waves, "water.spectral.waves", 1, 16, errors);
        checkRange(spectral.amplitude, "water.spectral.amplitude", 0.0f, 20.0f, errors);
        checkRange(spectral.wavelengthMin, "water.spectral.wavelength_min", 0.5f, 500.0f, errors);
        checkRange(spectral.wavelengthMax, "water.spectral.wavelength_max", 0.5f, 2000.0f, errors);
        if (spectral.wavelengthMax < spectral.wavelengthMin)
            errors.push_back("water.spectral.wavelength_max must be >= water.spectral.wavelength_min");
        checkFinite(spectral.windDirectionDegrees, "water.spectral.wind_direction_degrees", errors);
        checkRange(spectral.spreadDegrees, "water.spectral.spread_degrees", 0.0f, 180.0f, errors);
        checkRange(spectral.depth, "water.spectral.depth", 0.5f, 500.0f, errors);
    }

    if (s.version >= 11) {
        const auto& erosion = s.water.erosion;
        checkRange(erosion.capacity, "water.erosion.capacity", 0.0f, 5.0f, errors);
        checkRange(erosion.erodeRate, "water.erosion.erode_rate", 0.0f, 20.0f, errors);
        checkRange(erosion.depositRate, "water.erosion.deposit_rate", 0.0f, 20.0f, errors);
        checkRange(erosion.maxDelta, "water.erosion.max_delta", 0.0f, 20.0f, errors);
    }

    if (s.version >= 5 && s.water.model == "shallow") {
        const auto& shallow = s.water.shallow;
        checkRangeU(shallow.grid, "water.shallow.grid", 16, 256, errors);
        checkRange(shallow.domainSize, "water.shallow.domain_size", 10.0f, 2000.0f, errors);
        checkFinite(shallow.centerX, "water.shallow.center_x", errors);
        checkFinite(shallow.centerZ, "water.shallow.center_z", errors);
        checkRange(shallow.dt, "water.shallow.dt", 0.001f, 0.1f, errors);
        checkRange(shallow.depth, "water.shallow.depth", 0.1f, 100.0f, errors);
        checkRange(shallow.initialAmplitude, "water.shallow.initial_amplitude", 0.0f, 10.0f, errors);
        checkRange(shallow.damping, "water.shallow.damping", 0.0f, 2.0f, errors);
        if (shallow.boundary != "periodic" && shallow.boundary != "closed")
            errors.push_back("water.shallow.boundary must be 'periodic' or 'closed' (got '" + shallow.boundary +
                             "')");
        if (std::isfinite(shallow.depth) && shallow.depth > 0.0f && shallow.domainSize > 0.0f &&
            shallow.grid > 0 && std::isfinite(shallow.dt) && shallow.dt > 0.0f) {
            const float gravity = s.version >= 6 ? s.fields.gravity : 9.81f;
            const float dx = shallow.domainSize / static_cast<float>(shallow.grid);
            const float cfl = std::sqrt(std::max(gravity, 0.0f) * shallow.depth) * shallow.dt / dx;
            if (cfl > 0.7f)
                errors.push_back("water.shallow CFL (" + core::formatFloat(cfl) +
                                 ") must be <= 0.7; reduce dt or depth, or increase grid/domain_size");
        }
    }

    if (s.version >= 8) {
        if (s.world.operations.size() > MAX_WORLD_OPS)
            errors.push_back("world.operations must contain at most " + std::to_string(MAX_WORLD_OPS) + " items");
        for (std::size_t i = 0; i < s.world.operations.size(); ++i) {
            const std::string path = "world.operations[" + std::to_string(i) + "]";
            const WorldOp& op = s.world.operations[i];
            switch (op.kind) {
                case WorldOpKind::TerrainValley:
                case WorldOpKind::HydrologyRiver:
                    checkRange(op.centerX, path + ".center_x", -5000.0f, 5000.0f, errors);
                    checkRange(op.width, path + ".width", 0.5f, 1000.0f, errors);
                    checkRange(op.depth, path + ".depth", 0.0f, 100.0f, errors);
                    checkRange(op.meander, path + ".meander", 0.0f, 500.0f, errors);
                    checkRange(op.wavelength, path + ".wavelength", 1.0f, 5000.0f, errors);
                    if (op.kind == WorldOpKind::HydrologyRiver)
                        checkRange(op.wetness, path + ".wetness", 0.0f, 1.0f, errors);
                    break;
                case WorldOpKind::TerrainVolcano:
                    checkRange(op.centerX, path + ".center_x", -5000.0f, 5000.0f, errors);
                    checkRange(op.centerZ, path + ".center_z", -5000.0f, 5000.0f, errors);
                    checkRange(op.height, path + ".height", 0.0f, 500.0f, errors);
                    checkRange(op.radius, path + ".radius", 0.5f, 2000.0f, errors);
                    checkRange(op.craterRadius, path + ".crater_radius", 0.0f, 1000.0f, errors);
                    checkRange(op.craterDepth, path + ".crater_depth", 0.0f, 300.0f, errors);
                    break;
                case WorldOpKind::MaterialSnow:
                case WorldOpKind::MaterialGlacier:
                    checkRange(op.minHeight, path + ".min_height", -500.0f, 2000.0f, errors);
                    checkRange(op.maxHeight, path + ".max_height", -500.0f, 2000.0f, errors);
                    if (op.maxHeight < op.minHeight)
                        errors.push_back("'" + path + ".max_height' must be >= min_height");
                    checkRange(op.slopeMax, path + ".slope_max", 0.0f, 1.0f, errors);
                    checkRange(op.blend, path + ".blend", 0.0f, 1.0f, errors);
                    break;
                case WorldOpKind::WeatherClouds:
                    checkRange(op.coverage, path + ".coverage", 0.0f, 1.0f, errors);
                    checkRange(op.opacity, path + ".opacity", 0.0f, 1.0f, errors);
                    checkRange(op.darkness, path + ".darkness", 0.0f, 1.0f, errors);
                    checkRange(op.scale, path + ".scale", 0.00005f, 0.2f, errors);
                    checkRange(op.speed, path + ".speed", 0.0f, 5.0f, errors);
                    checkRange(op.cloudHeight, path + ".height", 1.0f, 1000.0f, errors);
                    break;
                case WorldOpKind::WeatherPrecipitation:
                    if (op.precipKind < 1 || op.precipKind > 3)
                        errors.push_back("'" + path + ".kind' must be rain, hail or snow");
                    checkRange(op.intensity, path + ".intensity", 0.0f, 1.0f, errors);
                    checkRange(op.rate, path + ".rate", 0.0f, 2.0f, errors);
                    checkRange(op.slant, path + ".slant", -2.0f, 2.0f, errors);
                    checkRange(op.fallSpeed, path + ".speed", 1.0f, 2000.0f, errors);
                    break;
                case WorldOpKind::TerrainCave:
                    checkRange(op.centerX, path + ".center_x", -5000.0f, 5000.0f, errors);
                    checkRange(op.centerY, path + ".center_y", -500.0f, 5000.0f, errors);
                    checkRange(op.centerZ, path + ".center_z", -5000.0f, 5000.0f, errors);
                    checkRange(op.radiusX, path + ".radius_x", 0.5f, 500.0f, errors);
                    checkRange(op.radiusY, path + ".radius_y", 0.5f, 500.0f, errors);
                    checkRange(op.radiusZ, path + ".radius_z", 0.5f, 500.0f, errors);
                    break;
                case WorldOpKind::FloraForest:
                    checkRange(op.centerX, path + ".center_x", -5000.0f, 5000.0f, errors);
                    checkRange(op.centerZ, path + ".center_z", -5000.0f, 5000.0f, errors);
                    checkRange(op.radius, path + ".radius", 1.0f, 2000.0f, errors);
                    checkRange(op.density, path + ".density", 0.0f, 1.0f, errors);
                    checkRange(op.minHeight, path + ".min_height", -500.0f, 2000.0f, errors);
                    checkRange(op.maxHeight, path + ".max_height", -500.0f, 2000.0f, errors);
                    if (op.maxHeight < op.minHeight)
                        errors.push_back("'" + path + ".max_height' must be >= min_height");
                    checkRange(op.canopyScale, path + ".scale", 0.02f, 5.0f, errors);
                    checkRange(op.blend, path + ".blend", 0.0f, 1.0f, errors);
                    break;
                case WorldOpKind::MaterialLava:
                    checkRange(op.centerX, path + ".center_x", -5000.0f, 5000.0f, errors);
                    checkRange(op.centerZ, path + ".center_z", -5000.0f, 5000.0f, errors);
                    checkRange(op.radius, path + ".radius", 1.0f, 1000.0f, errors);
                    checkRange(op.innerRadius, path + ".inner_radius", 0.0f, 1000.0f, errors);
                    if (op.innerRadius > op.radius)
                        errors.push_back("'" + path + ".inner_radius' must be <= radius");
                    checkRange(op.intensity, path + ".intensity", 0.0f, 5.0f, errors);
                    break;
                case WorldOpKind::WeatherEruption:
                    checkRange(op.centerX, path + ".center_x", -5000.0f, 5000.0f, errors);
                    checkRange(op.centerZ, path + ".center_z", -5000.0f, 5000.0f, errors);
                    checkRange(op.centerY, path + ".base_y", -500.0f, 2000.0f, errors);
                    checkRange(op.radius, path + ".radius", 0.5f, 500.0f, errors);
                    checkRange(op.height, path + ".height", 1.0f, 1000.0f, errors);
                    checkRange(op.intensity, path + ".intensity", 0.0f, 1.0f, errors);
                    break;
            }
        }
    }

    if (s.version >= 9) {
        if (s.world.geometry.size() > MAX_GEOMETRY)
            errors.push_back("world.geometry must contain at most " + std::to_string(MAX_GEOMETRY) + " items");
        if (!s.world.geometry.empty() && s.world.geometry[0].combine != GeomCombine::Union)
            errors.push_back("world.geometry[0].combine must be 'union'");
        for (std::size_t i = 0; i < s.world.geometry.size(); ++i) {
            const std::string path = "world.geometry[" + std::to_string(i) + "]";
            const GeomShape& shape = s.world.geometry[i];
            checkVec3Range(shape.center, path + ".center", -5000.0f, 5000.0f, errors);
            switch (shape.kind) {
                case GeomKind::Sphere:
                    checkRange(shape.radius, path + ".radius", 0.01f, 1000.0f, errors);
                    break;
                case GeomKind::Ellipsoid:
                    checkVec3Range(shape.radii, path + ".radii", 0.01f, 1000.0f, errors);
                    break;
                case GeomKind::Box:
                    checkVec3Range(shape.size, path + ".size", 0.01f, 2000.0f, errors);
                    break;
                case GeomKind::Prism:
                case GeomKind::Pyramid:
                case GeomKind::Polygon:
                    checkRangeU(shape.sides, path + ".sides", 3, 32, errors);
                    checkRange(shape.radius, path + ".radius", 0.01f, 1000.0f, errors);
                    if (shape.kind == GeomKind::Polygon) {
                        checkRange(shape.thickness, path + ".thickness", 0.01f, 500.0f, errors);
                    } else {
                        if (shape.kind == GeomKind::Prism)
                            checkRange(shape.topRadius, path + ".top_radius", 0.0f, 1000.0f, errors);
                        checkRange(shape.height, path + ".height", 0.01f, 2000.0f, errors);
                    }
                    break;
                case GeomKind::Torus:
                    checkRange(shape.majorRadius, path + ".major_radius", 0.01f, 1000.0f, errors);
                    checkRange(shape.minorRadius, path + ".minor_radius", 0.005f, 1000.0f, errors);
                    if (shape.minorRadius > shape.majorRadius)
                        errors.push_back("'" + path + ".minor_radius' must be <= major_radius");
                    break;
                case GeomKind::Capsule:
                    checkRange(shape.radius, path + ".radius", 0.01f, 500.0f, errors);
                    checkRange(shape.height, path + ".height", 0.02f, 2000.0f, errors);
                    if (shape.height < 2.0f * shape.radius)
                        errors.push_back("'" + path + ".height' must be >= 2*radius for capsule");
                    break;
                case GeomKind::Hyperboloid:
                    checkRange(shape.radius, path + ".radius", 0.01f, 1000.0f, errors);
                    checkRange(shape.topRadius, path + ".top_radius", 0.01f, 2000.0f, errors);
                    checkRange(shape.height, path + ".height", 0.02f, 2000.0f, errors);
                    if (shape.topRadius < shape.radius)
                        errors.push_back("'" + path + ".top_radius' must be >= radius for hyperboloid");
                    break;
                case GeomKind::Tetrahedron:
                case GeomKind::Octahedron:
                case GeomKind::Dodecahedron:
                case GeomKind::Icosahedron:
                    checkRange(shape.radius, path + ".radius", 0.01f, 1000.0f, errors);
                    break;
            }
        }
    }

    if (s.version >= 7) {
        const auto& optics = s.water.optics;
        checkVec3Range(optics.absorption, "water.optics.absorption", 0.0f, 10.0f, errors);
        checkRange(optics.ior, "water.optics.ior", 1.0f, 2.5f, errors);
        checkRange(optics.fresnel, "water.optics.fresnel", 0.0f, 1.0f, errors);
    }

    if (s.version >= 6) {
        const auto& f = s.fields;
        checkRange(f.gravity, "fields.gravity", 0.0f, 50.0f, errors);
        checkVec3Range(f.wind, "fields.wind", -100.0f, 100.0f, errors);
        checkRange(f.windGust, "fields.wind_gust", 0.0f, 1.0f, errors);
        checkRange(f.windPeriod, "fields.wind_period", 0.5f, 600.0f, errors);
        checkVec3Range(f.electric, "fields.electric", -100.0f, 100.0f, errors);
        checkVec3Range(f.magnetic, "fields.magnetic", -100.0f, 100.0f, errors);
        checkRange(f.objectDrag, "fields.object_drag", 0.0f, 5.0f, errors);
        checkRange(f.waterWindCoupling, "fields.water_wind_coupling", 0.0f, 5.0f, errors);
        checkRange(f.waterElectricCoupling, "fields.water_electric_coupling", 0.0f, 5.0f, errors);
        if (s.objects.size() > MAX_OBJECTS)
            errors.push_back("objects must contain at most " + std::to_string(MAX_OBJECTS) + " items");
        if (!s.objects.empty() && (!s.water.enabled || s.water.model != "shallow"))
            errors.push_back("objects require water.enabled = true and water.model = 'shallow'");
        for (std::size_t i = 0; i < s.objects.size(); ++i) {
            const std::string path = "objects[" + std::to_string(i) + "]";
            const auto& o = s.objects[i];
            checkVec3Range(o.position, path + ".position", -5000.0f, 5000.0f, errors);
            checkVec3Range(o.velocity, path + ".velocity", -500.0f, 500.0f, errors);
            checkRange(o.radius, path + ".radius", 0.1f, 10.0f, errors);
            checkRange(o.mass, path + ".mass", 0.05f, 1000.0f, errors);
            checkRange(o.charge, path + ".charge", -1000.0f, 1000.0f, errors);
        }
    }

    return result;
}

std::string canonicalJson(const Seed& s) {
    std::string out;
    out.reserve(1200);
    out += "{\"format\":" + quoteString(s.format);
    out += ",\"version\":" + std::to_string(s.version);
    out += ",\"id\":" + quoteString(s.id);
    out += ",\"description\":" + quoteString(s.description);
    out += ",\"domain\":" + quoteString(s.domain);
    out += ",\"seed\":" + std::to_string(s.seed);
    out += ",\"resolution\":{\"width\":" + std::to_string(s.resolution.width) + ",\"height\":" +
           std::to_string(s.resolution.height) + "}";
    out += ",\"camera\":{\"position\":" + vec3Json(s.camera.position) + ",\"target\":" + vec3Json(s.camera.target) +
           ",\"fov_degrees\":" + core::formatFloat(s.camera.fovDegrees) + "}";
    out += ",\"sun\":{\"azimuth_degrees\":" + core::formatFloat(s.sun.azimuthDegrees) +
           ",\"elevation_degrees\":" + core::formatFloat(s.sun.elevationDegrees) +
           ",\"intensity\":" + core::formatFloat(s.sun.intensity) + ",\"color\":" + vec3Json(s.sun.color) + "}";
    out += ",\"terrain\":{\"octaves\":" + std::to_string(s.terrain.octaves) +
           ",\"amplitude\":" + core::formatFloat(s.terrain.amplitude) +
           ",\"base_frequency\":" + core::formatFloat(s.terrain.baseFrequency) +
           ",\"lacunarity\":" + core::formatFloat(s.terrain.lacunarity) +
           ",\"gain\":" + core::formatFloat(s.terrain.gain) +
           ",\"ridge_mix\":" + core::formatFloat(s.terrain.ridgeMix) +
           ",\"warp\":" + core::formatFloat(s.terrain.warp) + "}";
    out += ",\"atmosphere\":{\"fog_density\":" + core::formatFloat(s.atmosphere.fogDensity) +
           ",\"fog_height_falloff\":" + core::formatFloat(s.atmosphere.fogHeightFalloff) +
           ",\"ambient\":" + core::formatFloat(s.atmosphere.ambient) +
           ",\"exposure\":" + core::formatFloat(s.atmosphere.exposure) +
           ",\"sky_zenith\":" + vec3Json(s.atmosphere.skyZenith) +
           ",\"sky_horizon\":" + vec3Json(s.atmosphere.skyHorizon) + "}";
    if (s.version >= 4) {
        const auto& spectral = s.water.spectral;
        out += ",\"water\":{\"enabled\":" + std::string(s.water.enabled ? "true" : "false") +
               ",\"level\":" + core::formatFloat(s.water.level) + ",\"model\":" + quoteString(s.water.model) +
               ",\"spectral\":{\"waves\":" + std::to_string(spectral.waves) +
               ",\"amplitude\":" + core::formatFloat(spectral.amplitude) +
               ",\"wavelength_min\":" + core::formatFloat(spectral.wavelengthMin) +
               ",\"wavelength_max\":" + core::formatFloat(spectral.wavelengthMax) +
               ",\"wind_direction_degrees\":" + core::formatFloat(spectral.windDirectionDegrees) +
               ",\"spread_degrees\":" + core::formatFloat(spectral.spreadDegrees) +
               ",\"depth\":" + core::formatFloat(spectral.depth) + "}";
        if (s.version >= 5 && s.water.model == "shallow") {
            const auto& shallow = s.water.shallow;
            out += ",\"shallow\":{\"grid\":" + std::to_string(shallow.grid) +
                   ",\"domain_size\":" + core::formatFloat(shallow.domainSize) +
                   ",\"center_x\":" + core::formatFloat(shallow.centerX) +
                   ",\"center_z\":" + core::formatFloat(shallow.centerZ) +
                   ",\"dt\":" + core::formatFloat(shallow.dt) +
                   ",\"depth\":" + core::formatFloat(shallow.depth) +
                   ",\"initial_amplitude\":" + core::formatFloat(shallow.initialAmplitude) +
                   ",\"damping\":" + core::formatFloat(shallow.damping) +
                   ",\"boundary\":" + quoteString(shallow.boundary) + "}";
        }
        if (s.version >= 7) {
            const auto& optics = s.water.optics;
            out += ",\"optics\":{\"enabled\":" + std::string(optics.enabled ? "true" : "false") +
                   ",\"absorption\":" + vec3Json(optics.absorption) +
                   ",\"ior\":" + core::formatFloat(optics.ior) +
                   ",\"fresnel\":" + core::formatFloat(optics.fresnel) + "}";
        }
        if (s.version >= 11) {
            const auto& erosion = s.water.erosion;
            out += ",\"erosion\":{\"enabled\":" + std::string(erosion.enabled ? "true" : "false") +
                   ",\"capacity\":" + core::formatFloat(erosion.capacity) +
                   ",\"erode_rate\":" + core::formatFloat(erosion.erodeRate) +
                   ",\"deposit_rate\":" + core::formatFloat(erosion.depositRate) +
                   ",\"max_delta\":" + core::formatFloat(erosion.maxDelta) + "}";
        }
        out += "}";
    } else {
        out += ",\"water\":{\"enabled\":" + std::string(s.water.enabled ? "true" : "false") +
               ",\"level\":" + core::formatFloat(s.water.level) + "}";
    }
    if (s.version >= 3) {
        out += ",\"animation\":{\"duration_seconds\":" + core::formatFloat(s.animation.durationSeconds) +
               ",\"fps\":" + std::to_string(s.animation.fps) +
               ",\"camera_orbit_degrees\":" + core::formatFloat(s.animation.cameraOrbitDegrees) +
               ",\"camera_orbit_period\":" + core::formatFloat(s.animation.cameraOrbitPeriod) +
               ",\"water_speed\":" + core::formatFloat(s.animation.waterSpeed) + "}";
        out += ",\"clouds\":{\"enabled\":" + std::string(s.clouds.enabled ? "true" : "false") +
               ",\"coverage\":" + core::formatFloat(s.clouds.coverage) +
               ",\"scale\":" + core::formatFloat(s.clouds.scale) +
               ",\"speed\":" + core::formatFloat(s.clouds.speed) +
               ",\"height\":" + core::formatFloat(s.clouds.height) +
               ",\"opacity\":" + core::formatFloat(s.clouds.opacity) + "}";
        out += ",\"ecosystem\":{\"type\":" + quoteString(s.ecosystem.type) + "}";
    }
    if (s.version >= 6) {
        const auto& f = s.fields;
        out += ",\"fields\":{\"gravity\":" + core::formatFloat(f.gravity) + ",\"wind\":" + vec3Json(f.wind) +
               ",\"wind_gust\":" + core::formatFloat(f.windGust) +
               ",\"wind_period\":" + core::formatFloat(f.windPeriod) + ",\"electric\":" + vec3Json(f.electric) +
               ",\"magnetic\":" + vec3Json(f.magnetic) + ",\"object_drag\":" + core::formatFloat(f.objectDrag) +
               ",\"water_wind_coupling\":" + core::formatFloat(f.waterWindCoupling) +
               ",\"water_electric_coupling\":" + core::formatFloat(f.waterElectricCoupling) + "}";
        out += ",\"objects\":[";
        for (std::size_t i = 0; i < s.objects.size(); ++i) {
            if (i != 0)
                out += ",";
            const auto& o = s.objects[i];
            out += "{\"position\":" + vec3Json(o.position) + ",\"velocity\":" + vec3Json(o.velocity) +
                   ",\"radius\":" + core::formatFloat(o.radius) + ",\"mass\":" + core::formatFloat(o.mass) +
                   ",\"charge\":" + core::formatFloat(o.charge) + "}";
        }
        out += "]";
    }
    if (s.version >= 8) {
        out += ",\"world\":{\"operations\":[";
        for (std::size_t i = 0; i < s.world.operations.size(); ++i) {
            if (i != 0)
                out += ",";
            const WorldOp& op = s.world.operations[i];
            switch (op.kind) {
                case WorldOpKind::TerrainValley:
                    out += "{\"op\":\"terrain.valley\",\"center_x\":" + core::formatFloat(op.centerX) +
                           ",\"width\":" + core::formatFloat(op.width) +
                           ",\"depth\":" + core::formatFloat(op.depth) +
                           ",\"meander\":" + core::formatFloat(op.meander) +
                           ",\"wavelength\":" + core::formatFloat(op.wavelength) + "}";
                    break;
                case WorldOpKind::TerrainVolcano:
                    out += "{\"op\":\"terrain.volcano\",\"center_x\":" + core::formatFloat(op.centerX) +
                           ",\"center_z\":" + core::formatFloat(op.centerZ) +
                           ",\"height\":" + core::formatFloat(op.height) +
                           ",\"radius\":" + core::formatFloat(op.radius) +
                           ",\"crater_radius\":" + core::formatFloat(op.craterRadius) +
                           ",\"crater_depth\":" + core::formatFloat(op.craterDepth) + "}";
                    break;
                case WorldOpKind::HydrologyRiver:
                    out += "{\"op\":\"hydrology.river\",\"center_x\":" + core::formatFloat(op.centerX) +
                           ",\"width\":" + core::formatFloat(op.width) +
                           ",\"depth\":" + core::formatFloat(op.depth) +
                           ",\"meander\":" + core::formatFloat(op.meander) +
                           ",\"wavelength\":" + core::formatFloat(op.wavelength) +
                           ",\"wetness\":" + core::formatFloat(op.wetness) + "}";
                    break;
                case WorldOpKind::MaterialSnow:
                case WorldOpKind::MaterialGlacier:
                    out += "{\"op\":\"" +
                           std::string(op.kind == WorldOpKind::MaterialSnow ? "material.snow" : "material.glacier") +
                           "\",\"min_height\":" + core::formatFloat(op.minHeight) +
                           ",\"max_height\":" + core::formatFloat(op.maxHeight) +
                           ",\"slope_max\":" + core::formatFloat(op.slopeMax) +
                           ",\"blend\":" + core::formatFloat(op.blend) + "}";
                    break;
                case WorldOpKind::WeatherClouds:
                    out += "{\"op\":\"weather.clouds\",\"coverage\":" + core::formatFloat(op.coverage) +
                           ",\"opacity\":" + core::formatFloat(op.opacity) +
                           ",\"darkness\":" + core::formatFloat(op.darkness) +
                           ",\"scale\":" + core::formatFloat(op.scale) +
                           ",\"speed\":" + core::formatFloat(op.speed) +
                           ",\"height\":" + core::formatFloat(op.cloudHeight) + "}";
                    break;
                case WorldOpKind::WeatherPrecipitation: {
                    const char* kindName = op.precipKind == 1 ? "rain" : (op.precipKind == 2 ? "hail" : "snow");
                    out += "{\"op\":\"weather.precipitation\",\"kind\":\"" + std::string(kindName) +
                           "\",\"intensity\":" + core::formatFloat(op.intensity) +
                           ",\"rate\":" + core::formatFloat(op.rate) +
                           ",\"slant\":" + core::formatFloat(op.slant) +
                           ",\"speed\":" + core::formatFloat(op.fallSpeed) + "}";
                    break;
                }
                case WorldOpKind::TerrainCave:
                    out += "{\"op\":\"terrain.cave\",\"center_x\":" + core::formatFloat(op.centerX) +
                           ",\"center_y\":" + core::formatFloat(op.centerY) +
                           ",\"center_z\":" + core::formatFloat(op.centerZ) +
                           ",\"radius_x\":" + core::formatFloat(op.radiusX) +
                           ",\"radius_y\":" + core::formatFloat(op.radiusY) +
                           ",\"radius_z\":" + core::formatFloat(op.radiusZ) + "}";
                    break;
                case WorldOpKind::FloraForest:
                    out += "{\"op\":\"flora.forest\",\"center_x\":" + core::formatFloat(op.centerX) +
                           ",\"center_z\":" + core::formatFloat(op.centerZ) +
                           ",\"radius\":" + core::formatFloat(op.radius) +
                           ",\"density\":" + core::formatFloat(op.density) +
                           ",\"min_height\":" + core::formatFloat(op.minHeight) +
                           ",\"max_height\":" + core::formatFloat(op.maxHeight) +
                           ",\"scale\":" + core::formatFloat(op.canopyScale) +
                           ",\"blend\":" + core::formatFloat(op.blend) + "}";
                    break;
                case WorldOpKind::MaterialLava:
                    out += "{\"op\":\"material.lava\",\"center_x\":" + core::formatFloat(op.centerX) +
                           ",\"center_z\":" + core::formatFloat(op.centerZ) +
                           ",\"radius\":" + core::formatFloat(op.radius) +
                           ",\"inner_radius\":" + core::formatFloat(op.innerRadius) +
                           ",\"intensity\":" + core::formatFloat(op.intensity) + "}";
                    break;
                case WorldOpKind::WeatherEruption:
                    out += "{\"op\":\"weather.eruption\",\"center_x\":" + core::formatFloat(op.centerX) +
                           ",\"center_z\":" + core::formatFloat(op.centerZ) +
                           ",\"base_y\":" + core::formatFloat(op.centerY) +
                           ",\"radius\":" + core::formatFloat(op.radius) +
                           ",\"height\":" + core::formatFloat(op.height) +
                           ",\"intensity\":" + core::formatFloat(op.intensity) + "}";
                    break;
            }
        }
        out += "]";
        if (s.version >= 9) {
            out += ",\"geometry\":[";
            for (std::size_t i = 0; i < s.world.geometry.size(); ++i) {
                if (i != 0)
                    out += ",";
                const GeomShape& shape = s.world.geometry[i];
                const char* combineName = shape.combine == GeomCombine::Union
                                              ? "union"
                                              : (shape.combine == GeomCombine::Subtract ? "subtract" : "intersect");
                out += "{\"op\":\"";
                switch (shape.kind) {
                    case GeomKind::Sphere: out += "geom.sphere"; break;
                    case GeomKind::Ellipsoid: out += "geom.ellipsoid"; break;
                    case GeomKind::Box: out += "geom.box"; break;
                    case GeomKind::Prism: out += "geom.prism"; break;
                    case GeomKind::Pyramid: out += "geom.pyramid"; break;
                    case GeomKind::Polygon: out += "geom.polygon"; break;
                    case GeomKind::Torus: out += "geom.torus"; break;
                    case GeomKind::Capsule: out += "geom.capsule"; break;
                    case GeomKind::Hyperboloid: out += "geom.hyperboloid"; break;
                    case GeomKind::Tetrahedron: out += "geom.tetrahedron"; break;
                    case GeomKind::Octahedron: out += "geom.octahedron"; break;
                    case GeomKind::Dodecahedron: out += "geom.dodecahedron"; break;
                    case GeomKind::Icosahedron: out += "geom.icosahedron"; break;
                }
                out += "\",\"combine\":" + quoteString(combineName) +
                       ",\"center\":" + vec3Json(shape.center);
                switch (shape.kind) {
                    case GeomKind::Sphere:
                    case GeomKind::Tetrahedron:
                    case GeomKind::Octahedron:
                    case GeomKind::Dodecahedron:
                    case GeomKind::Icosahedron:
                        out += ",\"radius\":" + core::formatFloat(shape.radius);
                        break;
                    case GeomKind::Ellipsoid:
                        out += ",\"radii\":" + vec3Json(shape.radii);
                        break;
                    case GeomKind::Box:
                        out += ",\"size\":" + vec3Json(shape.size);
                        break;
                    case GeomKind::Prism:
                        out += ",\"sides\":" + std::to_string(shape.sides) +
                               ",\"radius\":" + core::formatFloat(shape.radius) +
                               ",\"top_radius\":" + core::formatFloat(shape.topRadius) +
                               ",\"height\":" + core::formatFloat(shape.height);
                        break;
                    case GeomKind::Pyramid:
                        out += ",\"sides\":" + std::to_string(shape.sides) +
                               ",\"radius\":" + core::formatFloat(shape.radius) +
                               ",\"height\":" + core::formatFloat(shape.height);
                        break;
                    case GeomKind::Polygon:
                        out += ",\"sides\":" + std::to_string(shape.sides) +
                               ",\"radius\":" + core::formatFloat(shape.radius) +
                               ",\"thickness\":" + core::formatFloat(shape.thickness);
                        break;
                    case GeomKind::Torus:
                        out += ",\"major_radius\":" + core::formatFloat(shape.majorRadius) +
                               ",\"minor_radius\":" + core::formatFloat(shape.minorRadius);
                        break;
                    case GeomKind::Capsule:
                        out += ",\"radius\":" + core::formatFloat(shape.radius) +
                               ",\"height\":" + core::formatFloat(shape.height);
                        break;
                    case GeomKind::Hyperboloid:
                        out += ",\"radius\":" + core::formatFloat(shape.radius) +
                               ",\"top_radius\":" + core::formatFloat(shape.topRadius) +
                               ",\"height\":" + core::formatFloat(shape.height);
                        break;
                }
                if (s.version >= 12) {
                    out += ",\"rotation\":" + vec3Json(shape.rotation) +
                           ",\"spin\":" + vec3Json(shape.spin) +
                           ",\"orbit_center\":" + vec3Json(shape.orbitCenter) +
                           ",\"orbit_radius\":" + core::formatFloat(shape.orbitRadius) +
                           ",\"orbit_speed\":" + core::formatFloat(shape.orbitSpeed) +
                           ",\"orbit_phase\":" + core::formatFloat(shape.orbitPhase);
                }
                out += "}";
            }
            out += "]";
        }
        out += "}";
    }
    out += ",\"execution\":{\"backend\":" + quoteString(s.execution.backend) +
           ",\"max_steps\":" + std::to_string(s.execution.maxSteps) +
           ",\"shadow_steps\":" + std::to_string(s.execution.shadowSteps);
    if (s.version >= 2)
        out += ",\"samples\":" + std::to_string(s.execution.samples);
    out += ",\"render_scale\":" + core::formatFloat(s.execution.renderScale);
    if (s.version >= 13)
        out += std::string(",\"terrain_cache\":") + (s.execution.terrainCache ? "true" : "false");
    out += "}}";
    return out;
}

std::string prettyJson(const Seed& seed) {
    const std::string canonical = canonicalJson(seed);
    const auto parsed = core::parseJson(canonical);
    if (!parsed.value)
        return canonical;
    return core::dumpJson(*parsed.value, true) + "\n";
}

const WorldOp* lastOperation(const Seed& seed, WorldOpKind kind) {
    for (auto it = seed.world.operations.rbegin(); it != seed.world.operations.rend(); ++it)
        if (it->kind == kind)
            return &*it;
    return nullptr;
}

std::string seedId(const Seed& seed) { return core::sha256Hex(canonicalJson(seed)); }

std::string backendOrDefault(const Seed& seed, std::string_view overrideBackend) {
    return overrideBackend.empty() ? seed.execution.backend : std::string(overrideBackend);
}

} // namespace seedlab::seed
