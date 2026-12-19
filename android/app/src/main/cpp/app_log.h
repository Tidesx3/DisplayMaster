// The app's log: to logcat, and the last lines kept in memory for the "Report on GitHub" button.
// Reports are public, so never log addresses, PC names or pairing codes here.
#pragma once

#include <string>

namespace dm {

__attribute__((format(printf, 3, 4))) void app_log(int priority, const char* tag, const char* fmt, ...);

// The last lines, oldest first: "14:03:22.123 decoder broke: ...".
std::string recent_app_log();

// "-10002 (not supported)": NdkMediaError.h in words.
std::string media_error(long code);

}  // namespace dm
