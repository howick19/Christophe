#include "netif.h"

#ifndef IPV4_ROUTE_LOCAL
#define IPV4_ROUTE_LOCAL

struct nat_entry_t{
    ip_addr_t src_ip;       /** IP address that packet was received from */
    ip_addr_t src_gw;       /** IP address that packet was originally destined for */
    ip_addr_t dst_ip;       /** IP address of destination in new header */
    ip_addr_t dst_gw;       /** IP address of source in new header */
    struct netif *out_if;   /** Interface to output packet on */
    struct netif *in_if;    /** Interface packet was received on */
};

err_t nat_add_entry(struct nat_entry_t *entry);
err_t nat_remove_entry(struct nat_entry_t *entry);

err_t ip4_route_input_local(struct pbuf *p, struct netif *inp);

#endif // IPV4_ROUTE_LOCAL