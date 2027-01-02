// The modem as Windows' CellularAPI.dll sees it (\Device\PntRil): the SIM cards, the registration and the signal as the app
// tells them (phone.hpp, line C), or an empty slot. It makes no calls and sends no messages; such requests fail.
#pragma once
#include <memory>
#include <string>

#include "../file.hpp"
#include "../syscall.hpp"

namespace pn {

std::shared_ptr<File> ril_open(const std::u16string& device);
NTSTATUS ril_read(Call& c, const std::shared_ptr<File>& f, u64 buf, u32 len);
NTSTATUS ril_write(Call& c, const std::shared_ptr<File>& f, u64 buf, u32 len);

// \Device\WwanProt, the driver of the modems' network adapters. There are none: mobile data is Android's, and Windows has it
// as the network of the phone. WwanSvc ends when the driver is not there.
std::shared_ptr<File> wwan_open(const std::u16string& device);
NTSTATUS wwan_ioctl(Call& c, u32 code, u64 out, u32 out_len);

}  // namespace pn
