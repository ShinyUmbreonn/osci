#include "glb.h"
#include <array>
#include <cstdlib>
#include <cstring>
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#define CGLTF_IMPLEMENTATION
#include "../third/cgltf.h"
#pragma GCC diagnostic pop

namespace {
struct Reader {
    std::vector<Dot>& points;
    std::vector<std::vector<size_t>>& faces;
    std::vector<std::pair<size_t, size_t>>& lines;

    static void mul(const float* a, const float* b, float* o) {  // columns first
        for (int c = 0; c < 4; c++) for (int r = 0; r < 4; r++) {
            o[c * 4 + r] = 0;
            for (int k = 0; k < 4; k++) o[c * 4 + r] += a[k * 4 + r] * b[c * 4 + k];
        }
    }
    static Dot put(const float* m, const float* v) {
        return {m[0] * v[0] + m[4] * v[1] + m[8] * v[2] + m[12], m[1] * v[0] + m[5] * v[1] + m[9] * v[2] + m[13], m[2] * v[0] + m[6] * v[1] + m[10] * v[2] + m[14]};
    }

    void mesh(const cgltf_node& node) {
        float world[16];
        cgltf_node_transform_world(&node, world);
        std::vector<std::array<float, 16>> joints;  // with a skeleton the bones place it, in the pose it is saved in
        if (const cgltf_skin* s = node.skin)
            for (size_t i = 0; i < s->joints_count; i++) {
                float bone[16], back[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
                cgltf_node_transform_world(s->joints[i], bone);
                if (s->inverse_bind_matrices) cgltf_accessor_read_float(s->inverse_bind_matrices, i, back, 16);
                mul(bone, back, joints.emplace_back().data());
            }
        for (size_t k = 0; k < node.mesh->primitives_count; k++) {
            const cgltf_primitive& p = node.mesh->primitives[k];
            const cgltf_accessor* at = cgltf_find_accessor(&p, cgltf_attribute_type_position, 0);
            if (!at || at->count > (50u << 20)) continue;
            const cgltf_accessor *which = cgltf_find_accessor(&p, cgltf_attribute_type_joints, 0), *much = cgltf_find_accessor(&p, cgltf_attribute_type_weights, 0);
            const size_t base = points.size(), n = p.indices ? p.indices->count : at->count;
            for (size_t i = 0; i < at->count; i++) {
                float v[3]{}, w[4]{};
                cgltf_uint j[4]{};
                cgltf_accessor_read_float(at, i, v, 3);
                Dot d = put(world, v);
                if (!joints.empty() && which && much && cgltf_accessor_read_uint(which, i, j, 4) && cgltf_accessor_read_float(much, i, w, 4)) {
                    Dot sum;
                    float all = 0;
                    for (int b = 0; b < 4; b++) if (w[b] > 0 && j[b] < joints.size()) {
                        const Dot e = put(joints[j[b]].data(), v);
                        sum = {sum.x + e.x * w[b], sum.y + e.y * w[b], sum.z + e.z * w[b]};
                        all += w[b];
                    }
                    if (all > 0) d = {sum.x / all, sum.y / all, sum.z / all};
                }
                points.push_back(d);
            }
            auto idx = [&](size_t i) { return base + (p.indices ? cgltf_accessor_read_index(p.indices, i) : i); };
            auto good = [&](size_t i) { return i < points.size(); };
            auto face = [&](size_t a, size_t b, size_t c) { if (good(a) && good(b) && good(c)) faces.push_back({a, b, c}); };
            auto line = [&](size_t a, size_t b) { if (good(a) && good(b)) lines.push_back({a, b}); };
            switch (p.type) {
            case cgltf_primitive_type_triangles: for (size_t i = 0; i + 2 < n; i += 3) face(idx(i), idx(i + 1), idx(i + 2)); break;
            case cgltf_primitive_type_triangle_strip: for (size_t i = 0; i + 2 < n; i++) i & 1 ? face(idx(i + 1), idx(i), idx(i + 2)) : face(idx(i), idx(i + 1), idx(i + 2)); break;
            case cgltf_primitive_type_triangle_fan: for (size_t i = 1; i + 1 < n; i++) face(idx(0), idx(i), idx(i + 1)); break;
            case cgltf_primitive_type_lines: for (size_t i = 0; i + 1 < n; i += 2) line(idx(i), idx(i + 1)); break;
            case cgltf_primitive_type_line_strip:
            case cgltf_primitive_type_line_loop:
                for (size_t i = 0; i + 1 < n; i++) line(idx(i), idx(i + 1));
                if (p.type == cgltf_primitive_type_line_loop && n > 2) line(idx(n - 1), idx(0));
                break;
            default: break;
            }
        }
    }
    void walk(const cgltf_node& node) {
        if (node.mesh) mesh(node);
        for (size_t i = 0; i < node.children_count; i++) walk(*node.children[i]);
    }
};
}  // namespace

bool readGlb(const std::string& all, std::vector<Dot>& points, std::vector<std::vector<size_t>>& faces,
             std::vector<std::pair<size_t, size_t>>& lines, std::string& error) {
    cgltf_options options{};
    cgltf_data* d = nullptr;
    error = "that glb is damaged";
    if (cgltf_parse(&options, all.data(), all.size(), &d) != cgltf_result_success) return false;
    const std::unique_ptr<cgltf_data, decltype(&cgltf_free)> owner(d, cgltf_free);
    for (size_t i = 0; i < d->extensions_required_count; i++)
        if (strstr(d->extensions_required[i], "draco") || strstr(d->extensions_required[i], "meshopt")) {
            error = "that glb is compressed, export it without compression";
            return false;
        }
    if (cgltf_load_buffers(&options, d, nullptr) != cgltf_result_success || cgltf_validate(d) != cgltf_result_success) return false;
    Reader r{points, faces, lines};
    const cgltf_scene* s = d->scene ? d->scene : d->scenes_count ? d->scenes : nullptr;
    if (s) for (size_t i = 0; i < s->nodes_count; i++) r.walk(*s->nodes[i]);
    else for (size_t i = 0; i < d->nodes_count; i++) if (d->nodes[i].mesh) r.mesh(d->nodes[i]);
    error.clear();
    return true;
}
