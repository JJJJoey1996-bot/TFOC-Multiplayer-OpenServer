#pragma once
// Shared 32-bit 4GB Large Address Aware (LAA) PE checker & safe backup/patcher.
#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

namespace tfoc::pe {

struct LaaInfo {
    bool valid = false;
    bool is_pe32 = false;
    bool is_laa = false;
    bool is_aslr = false;
    uint16_t machine = 0;
    uint16_t characteristics = 0;
    uint16_t dll_characteristics = 0;
    uint32_t checksum = 0;
    uint32_t file_size = 0;
    std::string sha1_hex;
    std::string error;
};

inline uint32_t compute_pe_checksum(const std::vector<uint8_t>& data, size_t checksum_off) {
    uint64_t sum = 0;
    const size_t n = data.size();
    for (size_t i = 0; i + 1 < n; i += 2) {
        if (i == checksum_off || i == checksum_off + 2) continue;
        uint16_t w = uint16_t(data[i]) | (uint16_t(data[i + 1]) << 8);
        sum += w;
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    if (n & 1) {
        sum += data[n - 1];
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    sum = (sum & 0xFFFF) + (sum >> 16);
    return static_cast<uint32_t>(sum + n);
}

inline LaaInfo inspect_pe(const std::wstring& path) {
    LaaInfo info;
    HANDLE hf = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hf == INVALID_HANDLE_VALUE) {
        info.error = "File not found";
        return info;
    }
    LARGE_INTEGER sz{};
    GetFileSizeEx(hf, &sz);
    info.file_size = static_cast<uint32_t>(sz.QuadPart);
    uint8_t hdr[4096]{};
    DWORD rd = 0;
    ReadFile(hf, hdr, sizeof(hdr), &rd, nullptr);
    CloseHandle(hf);
    if (rd < 0x100 || hdr[0] != 'M' || hdr[1] != 'Z') {
        info.error = "Invalid DOS header";
        return info;
    }
    uint32_t pe_off = *reinterpret_cast<uint32_t*>(hdr + 0x3C);
    if (pe_off + 0x80 > rd || std::memcmp(hdr + pe_off, "PE\0\0", 4) != 0) {
        info.error = "Invalid PE header";
        return info;
    }
    info.machine = *reinterpret_cast<uint16_t*>(hdr + pe_off + 4);
    info.characteristics = *reinterpret_cast<uint16_t*>(hdr + pe_off + 22);
    uint16_t magic = *reinterpret_cast<uint16_t*>(hdr + pe_off + 24);
    info.is_pe32 = (info.machine == IMAGE_FILE_MACHINE_I386 && magic == 0x010B);
    info.is_laa = (info.characteristics & IMAGE_FILE_LARGE_ADDRESS_AWARE) != 0;
    info.dll_characteristics = *reinterpret_cast<uint16_t*>(hdr + pe_off + 24 + 70);
    info.is_aslr = (info.dll_characteristics & IMAGE_DLLCHARACTERISTICS_DYNAMIC_BASE) != 0;
    info.checksum = *reinterpret_cast<uint32_t*>(hdr + pe_off + 24 + 64);
    info.valid = true;
    return info;
}

inline bool enable_laa_with_backup(const std::wstring& path, std::wstring& msg_out) {
    LaaInfo info = inspect_pe(path);
    if (!info.valid) {
        msg_out = L"无法读取可执行文件，请检查路径。";
        return false;
    }
    if (!info.is_pe32) {
        msg_out = L"当前文件不是 32 位 PE32 程序，无需 4GB LAA 补丁。";
        return false;
    }
    if (info.is_laa && !info.is_aslr) {
        msg_out = L"TFOC.exe 已开启 4GB 大内存支持且已固定加载基址 (0x00400000)，无需重复修改。";
        return true;
    }

    std::wstring bak = path + L".bak_before_4gb";
    if (GetFileAttributesW(bak.c_str()) == INVALID_FILE_ATTRIBUTES) {
        if (!CopyFileW(path.c_str(), bak.c_str(), TRUE)) {
            msg_out = L"创建备份失败，请确认目录可写且游戏未运行。";
            return false;
        }
    }

    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        msg_out = L"读取目标文件失败。";
        return false;
    }
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    ifs.close();
    if (data.size() < 0x200) {
        msg_out = L"文件大小异常。";
        return false;
    }
    uint32_t pe_off = *reinterpret_cast<uint32_t*>(data.data() + 0x3C);
    uint16_t* chars = reinterpret_cast<uint16_t*>(data.data() + pe_off + 22);
    *chars |= IMAGE_FILE_LARGE_ADDRESS_AWARE;
    uint16_t* dll_chars = reinterpret_cast<uint16_t*>(data.data() + pe_off + 24 + 70);
    *dll_chars &= static_cast<uint16_t>(~IMAGE_DLLCHARACTERISTICS_DYNAMIC_BASE);
    size_t ck_off = pe_off + 24 + 64;
    uint32_t ck = compute_pe_checksum(data, ck_off);
    *reinterpret_cast<uint32_t*>(data.data() + ck_off) = ck;

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        msg_out = L"写入目标文件失败（请先关闭游戏）。";
        return false;
    }
    ofs.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    ofs.close();
    msg_out = L"已成功为 TFOC.exe 开启 4GB (LAA) 大内存支持，原文件已备份为 TFOC.exe.bak_before_4gb。";
    return true;
}

} // namespace tfoc::pe
