"""在独立构建目录生成 X1E 的 AIR 编译单元，保留上游源文件和缓存格式。"""

import argparse
from pathlib import Path


def replace_once(text, anchor, replacement):
    if text.count(anchor) != 1:
        raise ValueError(f"AIR 源文件版本不匹配，未找到唯一位置 {anchor[:70]!r}")
    return text.replace(anchor, replacement, 1)


def parser_source(text):
    anchor = "void sha256_bytes(const uint8_t *data, size_t len, uint8_t out[32]) {"
    return replace_once(text, anchor, anchor + """
    if (x1e_air::digest(data, len, nullptr, 0, out))
        return;""")


def cache_source(text):
    for digest, header, payload, length in (
        ("file_sha", "file_buf.data()", "payload.data()", "payload.size()"),
        ("calc_sha", "raw_data", "raw_data + 128", "payload_bytes"),
    ):
        original = f"""    std::vector<uint8_t> auth_buf;
    auth_buf.reserve(96 + {length});
    put_bytes(auth_buf, {header}, 96);
    put_bytes(auth_buf, {payload}, {length});
    uint8_t {digest}[32]{{}};
    nm::air::sha256_bytes(auth_buf.data(), auth_buf.size(), {digest});"""
        revised = f"""    uint8_t {digest}[32]{{}};
    if (!x1e_air::digest({header}, 96, {payload}, {length}, {digest}))
        return NM_AIR_CACHE_ERR_IO;"""
        text = replace_once(text, original, revised)
    # WebKit 图形进程的沙盒允许写缓存目录，但禁止 fsync 和 F_FULLFSYNC，原来会因此删掉刚写好的缓存。
    # 载入时要核对 SHA-256，断电留下的残缺文件只会重新编译，不必逐个强制刷盘。
    text = replace_once(text, """#ifdef F_FULLFSYNC
    if (::fcntl(fd, F_FULLFSYNC) == 0) return true;
#endif
    return ::fsync(fd) == 0;""", """    return ::fsync(fd) == 0 || errno == EPERM;""")
    # 旧缓存可能把线程组内存编译成设备写入。保留顶点和片段着色器的缓存。
    marker = "    put_lstr(buf, nm_air_compiler_revision());"
    return replace_once(text, marker, marker + """
    if (!primary_fe || primary_fe->type == NM_AIR_STAGE_COMPUTE)
        put_lstr(buf, "x1e-threadgroup-pointer-v1");""")


def lowering_source(text):
    text = replace_once(text, "            AirArgMeta arg = raw_arg;", """            const uint32_t tid = fn.arg_type_ids[raw_arg.arg_index];
            // Some compute libraries omit air.address_space. The LLVM pointer
            // still identifies threadgroup memory, which has its own slot 0.
            const bool shared = entry_.stage == AirStage::Compute &&
                raw_arg.kind == AirArgKind::Buffer && raw_arg.address_space == 0 &&
                tid < cur_mod_->types.size() && cur_mod_->types[tid].kind == TypeKind::Pointer &&
                cur_mod_->types[tid].addr_space == 3;
            const bool resolve = shared || raw_arg.fc_pred_global_val_id != UINT32_MAX ||
                                 raw_arg.location_index_global_val_id != UINT32_MAX ||
                                 raw_arg.array_length_global_val_id != UINT32_MAX;
            AirArgMeta arg;
            if (resolve) arg = raw_arg;
            if (shared) arg.address_space = 3;""")
    text = replace_once(text, "const uint32_t vid = fn.arg_value_ids[arg.arg_index];\n"
                        "            const uint32_t tid = fn.arg_type_ids[arg.arg_index];",
                        "const uint32_t vid = fn.arg_value_ids[raw_arg.arg_index];")
    text = replace_once(text, "bind_single_entry_arg(arg, tid, explicit_frag_vars,",
                        "bind_single_entry_arg(resolve ? arg : raw_arg, tid, explicit_frag_vars,")
    text = replace_once(text, """        std::string op = name;
        if (starts_with(op, "air.fast_")) {
            op = "air." + op.substr(9);
        }""", """        std::string normalized;
        if (starts_with(name, "air.fast_")) {
            normalized.reserve(name.size() - 5);
            normalized.assign("air.").append(name, 9, std::string::npos);
        }
        const std::string &op = normalized.empty() ? name : normalized;""")
    marker = '        if ((starts_with(op, "air.sin.") || starts_with(op, "llvm.sin.")) && a0()) {'
    text = replace_once(text, marker, """        if (name == "air.fast_sincos.f32" && args.size() == 2 && a0() && args[1].is_ptr &&
            inst.type_id < cur_mod_->types.size() && cur_mod_->types[inst.type_id].kind == TypeKind::Float) {
            // Metal returns sine and writes cosine through the thread reference.
            AirVal cosine;
            cosine.type_id = inst.type_id;
            cosine.ssa = nir_fcos(&b_, a0());
            if (!lower_store(args[1].ptr, cosine, 4)) return false;
            out.type_id = inst.type_id;
            out.ssa = nir_fsin(&b_, a0());
            return true;
        }
        if (name == "air.fast_sinpi.f32" && a0()) {
            // Reduce to [-1, 1] before multiplying by pi, then fold the
            // outer quarters so integer inputs have an exact zero.
            nir_def *x = a0();
            nir_def *cycles = nir_fround_even(&b_, nir_fmul_imm(&b_, x, 0.5));
            nir_def *r = nir_fsub(&b_, x, nir_fmul_imm(&b_, cycles, 2.0));
            nir_def *fold = nir_fsub(&b_, nir_fsign(&b_, r), r);
            nir_def *inner = nir_flt(&b_, nir_fabs(&b_, r), nir_imm_float(&b_, 0.5));
            out.ssa = nir_fsin(&b_, nir_fmul_imm(&b_, nir_bcsel(&b_, inner, r, fold), 3.141592653589793));
            return true;
        }
""" + marker)
    return replace_once(text, 'std::to_string(arg.arg_index) + " (" + arg.arg_name + ")");',
                        '''std::to_string(arg.arg_index) + " (" + arg.arg_name + ")" +
                                " phase=AIR-entry kind=" + std::to_string(static_cast<unsigned>(arg.kind)) +
                                " type=" + arg.type_name + " addrspace=" + std::to_string(arg.address_space) +
                                " size=" + std::to_string(arg.type_size) + " access=" + std::to_string(arg.access));''')


def cabi_source(text):
    anchor = """    nm::air::AirModule mod;
    if (!nm::air::parse_air_bitcode(bc_ptr, bc_size, mod, err)) {"""
    replacement = """    struct X1EFcCache {
        std::mutex mu;
        std::unordered_map<std::string, std::vector<NmAirFuncConstInfo>> map;
    };
    static X1EFcCache &fc_cache = *new X1EFcCache();
    uint8_t bc_digest[32]{};
    (void)x1e_air::digest(bc_ptr, bc_size, nullptr, 0, bc_digest);
    std::string fc_key;
    fc_key.reserve(32 + sizeof(size_t) + 64);
    fc_key.append(reinterpret_cast<const char *>(bc_digest), 32);
    fc_key.append(reinterpret_cast<const char *>(&bc_size), sizeof(bc_size));
    if (function_name) fc_key.append(function_name);
    {
        std::lock_guard<std::mutex> lk(fc_cache.mu);
        auto it = fc_cache.map.find(fc_key);
        if (it != fc_cache.map.end()) {
            const auto &vec = it->second;
            if (vec.empty()) return NM_AIR_OK;
            auto *cached_arr = static_cast<NmAirFuncConstInfo *>(
                std::calloc(vec.size(), sizeof(NmAirFuncConstInfo)));
            if (!cached_arr) return NM_AIR_ERR_OUT_OF_MEMORY;
            std::memcpy(cached_arr, vec.data(), vec.size() * sizeof(NmAirFuncConstInfo));
            *out_fcs = cached_arr;
            *out_count = static_cast<uint32_t>(vec.size());
            return NM_AIR_OK;
        }
    }

    nm::air::AirModule mod;
    if (!nm::air::parse_air_bitcode(bc_ptr, bc_size, mod, err)) {"""
    text = replace_once(text, anchor, replacement)

    tail_anchor = """    if (mod.func_constants.empty()) {
        return NM_AIR_OK;
    }

    auto *arr = static_cast<NmAirFuncConstInfo *>(
        std::calloc(mod.func_constants.size(), sizeof(NmAirFuncConstInfo)));
    if (!arr) return NM_AIR_ERR_OUT_OF_MEMORY;

    for (size_t i = 0; i < mod.func_constants.size(); ++i) {
        const auto &fc = mod.func_constants[i];
        arr[i].index = fc.index;
        arr[i].type = nm::air::encode_air_fc_type_str(fc.type_name);
        arr[i].required = fc.required ? 1u : 0u;
        arr[i].specialized = 0u;
        std::snprintf(arr[i].name, sizeof(arr[i].name), "%s", fc.user_name.c_str());
    }

    *out_fcs = arr;
    *out_count = static_cast<uint32_t>(mod.func_constants.size());
    return NM_AIR_OK;"""
    tail_replacement = """    std::vector<NmAirFuncConstInfo> built(mod.func_constants.size());
    for (size_t i = 0; i < mod.func_constants.size(); ++i) {
        const auto &fc = mod.func_constants[i];
        built[i].index = fc.index;
        built[i].type = nm::air::encode_air_fc_type_str(fc.type_name);
        built[i].required = fc.required ? 1u : 0u;
        built[i].specialized = 0u;
        std::snprintf(built[i].name, sizeof(built[i].name), "%s", fc.user_name.c_str());
    }
    {
        std::lock_guard<std::mutex> lk(fc_cache.mu);
        if (fc_cache.map.size() >= 512u) fc_cache.map.clear();
        fc_cache.map.emplace(std::move(fc_key), built);
    }
    if (built.empty()) {
        return NM_AIR_OK;
    }

    auto *arr = static_cast<NmAirFuncConstInfo *>(
        std::calloc(built.size(), sizeof(NmAirFuncConstInfo)));
    if (!arr) return NM_AIR_ERR_OUT_OF_MEMORY;
    std::memcpy(arr, built.data(), built.size() * sizeof(NmAirFuncConstInfo));

    *out_fcs = arr;
    *out_count = static_cast<uint32_t>(built.size());
    return NM_AIR_OK;"""
    includes = "#include <mutex>\n#include <unordered_map>\n#include <vector>\n"
    return includes + replace_once(text, tail_anchor, tail_replacement)


def prepare(source, output):
    if source.resolve() == output.resolve():
        raise ValueError("请使用独立输出目录")
    output.mkdir(parents=True, exist_ok=True)
    for name, transform in (("air_to_nir.cpp", lowering_source),
                            ("air_to_nir_cabi.cpp", cabi_source),
                            ("air_cache.cpp", cache_source),
                            ("mtlb_parser.cpp", parser_source)):
        text = transform((source / name).read_text())
        if name != "air_to_nir.cpp":
            text = replace_once(text, '#include "air_to_nir/mtlb_parser.hpp"',
                                '#include "air_to_nir/mtlb_parser.hpp"\n#include "X1EAirDigest.hpp"')
        (output / name).write_text(text)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    prepare(args.source, args.output)
