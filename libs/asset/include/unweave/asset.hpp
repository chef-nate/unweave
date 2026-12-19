#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unweave/shader_resources.hpp>
#include <variant>
#include <vector>

namespace unweave::asset {
// Paths to the local cook and supporting files. Only zlib may be empty.
struct Inputs {
    std::filesystem::path containers, key, mappings, oodle, zlib;
};

enum class Stage : std::uint8_t { hosting, initialization, mounting, discovery, reading };
struct Error {
    Stage stage;
    std::string message;
};

struct Package {
    std::string path;
    std::optional<std::uint64_t> id; // IoStore package ID, absent for PAK entries.
};

struct Container {
    std::string name;
    std::vector<Package> packages;
};

struct Timings {
    std::chrono::nanoseconds hosting, initialization, mounting, discovery;
};

struct Inventory {
    std::vector<Container> containers;
    std::size_t package_count = 0;
    std::vector<std::string> maps; // Unique game .umap paths, including sublevels.
    Timings elapsed{};
};

struct ObjectIdentity {
    std::string path, class_name, container;
    int export_index; // Zero-based within the owning package.
};

struct Reference {
    std::string field;
    ObjectIdentity target;
};

struct ExportInfo {
    ObjectIdentity identity;
    int property_count;
    // One direct Parent, PersistentLevel or StaticMesh link when present.
    std::optional<Reference> reference;
};

struct PackageInfo {
    Package package;
    std::string name, container;
    int export_count, import_count;
    std::optional<ExportInfo> selected;
};

// Unreal coordinates, centimetres, Z up. Quaternion order is XYZW.
struct Transform {
    std::array<float, 3> translation{};
    std::array<float, 4> rotation{0, 0, 0, 1};
    std::array<float, 3> scale{1, 1, 1};
    bool operator==(const Transform&) const = default;
};

struct Stream {
    ObjectIdentity source;
    int slot;
    std::string world;
    Transform relative, world_transform;
    std::optional<std::size_t> level; // Index into Scene::levels when followed.
};

struct Actor {
    ObjectIdentity identity;
    int slot;
    std::optional<int> root_export;
};

struct BodySettings {
    std::string enabled, channel, profile;
};
struct Primitive {
    enum class Kind { box, sphere, capsule } kind;
    std::optional<std::array<float, 3>> box_extent;
    std::optional<float> radius, half_height;
    std::optional<BodySettings> body;
};
struct Component {
    ObjectIdentity identity;
    std::optional<int> actor_export; // Absent for level-owned model components.
    std::optional<int> parent_export;
    std::string socket;
    bool absolute_location, absolute_rotation, absolute_scale;
    // Non-spatial components have neither transform. Broken attachments lack world.
    std::optional<Transform> relative, world;
    std::optional<Primitive> primitive;
};

struct ObjectLink {
    int package_index{}; // Signed UE index. Zero is an explicit null.
    std::optional<ObjectIdentity> target;
};
enum class MeshKind { single, instanced, hierarchical, spline };
using Matrix = std::array<float, 16>; // UE row vectors. Translation at 12..14.
struct Instance {
    Matrix local;
    std::optional<Matrix> world;
};
struct Color {
    std::uint8_t b, g, r, a;
};
struct PaintedVertex {
    std::array<float, 3> position;
    std::array<float, 4> normal;
    Color color;
};
struct ComponentLOD {
    std::string build_id;
    std::vector<Color> override_colors;
    std::vector<PaintedVertex> painted_vertices;
};
using Vector3 = std::array<float, 3>;
struct InstanceCluster {
    Vector3 min, max;
    int first_child, last_child, first_instance, last_instance;
    Vector3 min_scale, max_scale;
    int has_scale;
};
struct MeshComponent {
    std::size_t component; // Level::components, including the single placement transform.
    MeshKind kind;
    ObjectLink mesh;
    std::optional<BodySettings> body;
    // Absent tag, empty for a local tag, otherwise the owning template path.
    std::optional<std::string> mesh_source, overrides_source;
    std::optional<bool> visible, hidden_in_game, render_in_main_pass;
    std::optional<int> start_cull_distance, end_cull_distance, built_instances;
    std::vector<InstanceCluster> clusters;
    std::vector<ObjectLink> overrides;
    std::vector<ComponentLOD> lods;
    std::string instance_source;
    std::vector<Instance> instances; // Index is the original source identity.
    std::optional<int> custom_stride, random_seed;
    std::vector<float> custom_data;
    std::vector<int> sorted_instances, reorder;
    std::vector<std::string> issues;
    std::size_t placement_count() const;
    std::optional<std::span<const float>> custom_values(std::size_t source) const;
};
struct Coverage {
    int actor_slots, null_actors, duplicate_actors, stream_slots, null_streams;
    int non_components; // Other directly actor-owned exports, e.g. bookmarks.
};

using UV = std::array<float, 2>;
using Float4 = std::array<float, 4>;
struct ShadowChannels {
    std::vector<uint8_t> valid;
    std::optional<Float4> penumbra;
};
struct Lightmap {
    std::optional<UV> scale, bias;
    std::vector<ObjectLink> textures, virtual_textures; // HQ then LQ
    ObjectLink sky_occlusion, ao, shadow;
    std::vector<Float4> scales, adds;
    ShadowChannels channels;
};
struct ShadowMap {
    std::optional<UV> scale, bias;
    ObjectLink texture;
    ShadowChannels channels;
};
struct MeshBuild {
    std::string light_type, shadow_type;
    std::vector<std::string> lights, shadow_lights, irrelevant;
    std::optional<Lightmap> lightmap;
    std::optional<ShadowMap> shadow;
    struct Bias {
        UV light, shadow;
    };
    std::vector<Bias> instances;
};
struct PropertyField {
    std::string name;
    int index;
    std::variant<std::monostate, float, bool, int, Float4, Color, ObjectLink, std::string, Vector3>
        value;
    std::string unsupported;
};
struct Level {
    Coverage coverage{};
    ObjectIdentity world, persistent_level;
    Transform placement;
    std::vector<Stream> streams;
    std::vector<Actor> actors;
    std::vector<Component> components;
    std::vector<MeshComponent> meshes;
    ObjectLink registry;
    std::unordered_map<std::string, MeshBuild> builds; // ComponentLOD::build_id within this level.
    std::unordered_map<int, std::vector<PropertyField>>
        environment; // Actor or component export index.
    std::vector<std::string> issues;
};

enum class Scope { persistent, referenced };
struct Scene {
    std::vector<Level> levels; // Root first, one entry per loaded occurrence.
};

struct UVChannelInfo {
    bool initialized, override_densities;
    std::array<float, 4> local_densities;
};
struct MaterialSlot {
    std::string name;
    ObjectLink material;
    std::optional<UVChannelInfo> uv_info;
};
struct Bounds {
    Vector3 origin, extent;
    float radius;
};
struct Section {
    int material_slot, first_index, triangles, min_vertex, max_vertex;
    int collision, cast_shadow, force_opaque, ray_tracing, distance_field;
};
struct TangentFrame {
    Vector3 x, y, z;
    float sign;
};
struct PackedBasis {
    std::uint32_t x, z; // Signed bytes XYZW, Z.w holds handedness.
    TangentFrame unpack() const;
};
struct IndexBuffer {
    std::vector<std::uint32_t> values;
    std::optional<int> source_bits;
};
struct MeshLOD {
    std::optional<float> screen_size;
    float max_deviation{};
    int uv_channels{};
    bool full_precision_uvs{}, high_precision_tangents{};
    std::vector<Section> sections;
    std::vector<Vector3> positions;
    std::vector<PackedBasis> basis;
    std::vector<std::array<float, 2>> uvs; // Vertex-major, then channel.
    std::vector<Color> colors;
    IndexBuffer indices, reversed, depth, reversed_depth, wireframe, adjacency;
    std::vector<std::string> issues;
    bool available() const;
    bool accepts_paint(const ComponentLOD&) const;
};
struct CollisionShape {
    struct Box {
        Vector3 center, rotation, dimensions;
    }; // Pitch, yaw, roll in degrees.
    struct Sphere {
        Vector3 center;
        float radius;
    };
    struct Capsule {
        Vector3 center, rotation;
        float radius;
        std::optional<float> end_radius;
        float length;
    }; // Segment excluding end caps.
    struct Convex {
        Transform local;
        std::vector<Vector3> vertices;
        std::vector<int> indices;
    };
    std::string name, enabled;
    float rest_offset;
    bool contributes_mass;
    std::variant<Box, Sphere, Capsule, Convex> geometry;
};
struct Collision {
    std::string guid, trace, physics, response;
    std::optional<BodySettings> defaults;
    struct Cooked {
        std::string format;
        int bytes;
        int64_t offset;
        uint32_t flags;
    };
    std::vector<Cooked> opaque;
    std::vector<CollisionShape> shapes;
};
struct StaticMesh {
    ObjectIdentity identity;
    std::optional<Bounds> bounds;
    std::optional<int> lightmap_coordinate;
    ObjectLink body_setup, complex_collision;
    std::optional<Collision> collision;
    int collision_lod{};
    bool shared_lighting{};
    std::uint32_t nanite_triangles{};
    std::vector<MaterialSlot> materials;
    std::vector<MeshLOD> lods;
    const ObjectLink& material_for(const MeshComponent&, const Section&) const;
    std::vector<std::string> issues;
};
using Geometry = std::unordered_map<std::string, std::expected<StaticMesh, Error>>;
inline constexpr int mesh_batch_size = 32;
struct MeshProgress {
    std::size_t requested{}, complete{}, partial{}, failed{}, lods{}, sections{}, vertices{},
        triangles{};
    size_t bodies{}, boxes{}, spheres{}, capsules{}, convex{}, opaque{}, convex_vertices{};
    std::uint64_t allocated_bytes{}; // Managed allocation on the reader thread.
};

struct ParameterKey {
    std::string name;
    int number, association, index; // -1 association means missing identity.
};
enum class ParameterKind { scalar = 1, vector, texture, static_switch, static_mask, layers };
struct Parameter {
    ParameterKind kind;
    ParameterKey key;
    std::string legacy, guid;
    std::optional<std::array<float, 4>> value;
    bool overrides{};
    ObjectLink texture;
    std::string layer_key;
};
struct CachedDefault {
    enum class Kind {
        scalar,
        vector,
        double_vector,
        texture,
        font,
        runtime_virtual,
        sparse_volume,
        static_switch
    };
    Kind kind;
    ParameterKey key;
    std::variant<float, Float4, std::array<double, 4>, std::string, bool> value;
    std::optional<int> primitive_index, font_page;
    std::optional<bool> dynamic_switch;
};
struct NumericExpression {
    ParameterKey key;
    std::string type;
    int default_offset;
};
struct TextureExpression {
    ParameterKey key;
    int index;
    std::string sampler;
    int virtual_layer;
};
struct BufferLayout {
    std::string name;
    int layout_flags;
    uint32_t hash, size;
    int slot, flags;
    struct Member {
        int offset, type;
    };
    std::vector<Member> members;
};
struct Uniforms {
    struct VirtualStack {
        uint32_t layers;
        std::array<int, 8> indices;
        int preallocated;
    };
    std::vector<std::string> collections;
    std::vector<VirtualStack> virtual_stacks;
    std::vector<uint32_t> name_offsets;
    std::vector<uint8_t> defaults;
    std::vector<NumericExpression> numeric;
    std::vector<std::vector<TextureExpression>> textures;
    std::optional<BufferLayout> layout;
    struct Program {
        uint32_t offset, size;
        int field, count;
    };
    struct Field {
        int offset, component;
        std::string type;
    };
    int buffer_size;
    std::vector<uint8_t> opcodes;
    std::vector<std::string> names;
    std::vector<Program> programs;
    std::vector<Field> fields;
};
struct MaterialResource {
    std::string hash, platform, quality, feature, map_id;
    std::vector<uint8_t> frozen;
    std::optional<Uniforms> uniforms;
    std::optional<FrozenMetadata> metadata;
};
struct Material {
    ObjectIdentity identity;
    bool instance;
    ObjectLink parent;
    bool static_permutation, cached;
    // Serialized base and override fields only. Omission does not specify a default.
    std::vector<PropertyField> properties;
    std::vector<Parameter> parameters;
    std::vector<CachedDefault> defaults;
    std::optional<std::vector<int>> remap;
    std::optional<std::vector<ObjectLink>> references;
    std::vector<std::optional<MaterialResource>> resources;
    std::vector<std::string> issues;
};
using Materials = std::unordered_map<std::string, std::expected<Material, Error>>;

struct Mip {
    std::int64_t offset;
    int width, height, depth, elements;
    std::uint32_t disk_size, bulk_flags;
};
struct Texture {
    ObjectIdentity identity;
    std::string format, compression, filter, group;
    std::array<std::string, 3> address;
    int width, height, slices, first_serialized;
    bool srgb, cube, virtual_texture;
    std::vector<Mip> mips;
    std::optional<size_t> ordinal;
    std::vector<std::uint8_t> payload;
};
enum class PixelLayout { r8, rg8, rgba8, rgb16f, rgba16f };
struct Image {
    int width, height;
    PixelLayout layout;
    std::vector<std::uint8_t> pixels;
};
// One stored slice, without gamma conversion or normal reconstruction.
std::expected<Image, Error> decode(const Texture&, size_t slice = 0);

class Session {
  public:
    static std::expected<std::unique_ptr<Session>, Error> open(const Inputs&);
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    // All returned paths and IDs remain valid after the session closes.
    std::expected<Inventory, Error> discover();
    // Physical package filename or /Root/Package[.Export[:Child.Nested]] in UTF-8.
    // Package-only reads leave selected empty. Discovery is independent.
    std::expected<PackageInfo, Error> read(std::string_view path);

    std::expected<Material, Error> read_material(std::string_view path);
    // Immutable across map selections on this mount. Results outlive the session.
    std::expected<std::shared_ptr<const ShaderCatalog>, Error>
    shader_catalog(std::stop_token stop = {});
    std::expected<ShaderPayload, Error> read_group(const ShaderArchive&, size_t group);
    // Omit the serialized array ordinal for metadata alone.
    std::expected<Texture, Error> read_texture(std::string_view path,
                                               std::optional<size_t> ordinal = {});
    std::expected<StaticMesh, Error> read_mesh(std::string_view path);
    // Keys are exact resolved export paths. Cancelled batches contain only attempted resources.
    Geometry read_meshes(const Scene&, std::stop_token stop = {},
                         const std::function<void(const MeshProgress&)>& progress = {},
                         int workers = 1);

    // Select a virtual world export. Referenced streams do not imply runtime visibility.
    std::expected<Scene, Error> read_scene(std::string_view world, Scope scope = Scope::persistent,
                                           std::stop_token stop = {},
                                           const std::function<void(const Level&)>& progress = {});

  private:
    std::expected<StaticMesh, Error> load_mesh(std::string_view path, std::uint64_t& allocated);
    Session() = default;
    void* handle_ = nullptr;
    Timings elapsed_{};
    std::shared_ptr<const ShaderCatalog> catalog_;
};
} // namespace unweave::asset
