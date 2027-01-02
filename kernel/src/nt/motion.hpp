#pragma once
#include "../file.hpp"

namespace pn {
void motion_host_init();
void motion_line(const std::string& line);
bool motion_demand(u32& seen, std::string& line);
std::shared_ptr<File> motion_open(const std::u16string& path);
NTSTATUS motion_read(Call& c, const std::shared_ptr<File>& f, u64 buf, u32 len);
NTSTATUS motion_ioctl(Call& c, const std::shared_ptr<File>& f, u32 code, u64 in, u32 in_len, u64 out, u32 out_len);
}
