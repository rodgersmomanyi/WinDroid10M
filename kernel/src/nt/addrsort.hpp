// The order in which to try the addresses of a host.
#pragma once

#include <sys/socket.h>

#include <vector>

namespace pn {

// Indices into the list, best first, by the rules of RFC 6724 (destination address selection). IPv4 addresses may
// come as they are or mapped into IPv6.
std::vector<unsigned> address_order(const std::vector<sockaddr_storage>& list);

// How a connection over TCP ended: 0 or an errno. When one to the internet over IPv6 got no answer, the network has IPv6 addresses
// but no way out for them, and address_order() puts IPv4 first, for all programs, until another such connection comes about or
// Android tells of another network. Windows' HTTP stacks try one address after the other and wait for each.
void connection_ended(const sockaddr_storage& to, int error);

}  // namespace pn
