// The phone's vibration motor: a device that Windows finds, and what the app is told of it.
#pragma once
#include <memory>
#include <string>

#include "../file.hpp"

namespace pn {

// In a session's first process, when the registry is there: the device, and what a phone's maker says of its buttons.
// POCKETNT_MOTOR=0: the phone has none.
void haptics_init();
std::shared_ptr<File> haptics_open(const std::u16string& device);
NTSTATUS haptics_ioctl(File& f, u32 code, u64 in, u32 in_len);  // \Device\PntVib

// In the session's host. A display hears (tell_motor() in win32k/host.cpp):
//   V <strength>    the motor is to run, 1 to 100 percent strong, until the next of these lines; 0: it is to stop
void haptics_host_init();
struct MotorTold {  // to one display
    bool any = false, runs = false;
    u16 starts = 0;
};
bool haptics_news(MotorTold& told, std::string& line);  // false: nothing new

}  // namespace pn
