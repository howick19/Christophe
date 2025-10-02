#include "lwip/ip_addr.h"
#include "lwip/err.h"
#include "lwipopts.h"
#include "lwip/ip4.h"
#include "lwip/inet_chksum.h"
#include "lwip/ip.h"
#include "lwip/tcp.h"
#include "lwip/prot/tcp.h"
#include "lwip/prot/udp.h"
#include "lwip/etharp.h"
#include "inet_chksum.h"
#include "lwip/prot/tcp.h"
#include "lwip/prot/udp.h"
#include "lwip.h"
#include "ip.h"
#include "pbuf.h"
#include "ip4_route_local.h"


#define NAT_PORT    4000
#define NAT_MAX_ENTRIES 2

/** @todo make these more dynamic */
struct nat_table_t {
  int active_entires;
  struct nat_entry_t nat_entries[NAT_MAX_ENTRIES];
};

struct nat_table_t nat_table;

err_t ip4_route_input_local(struct pbuf *p, struct netif *inp)
{
  /** No entries in NAT, continue as normal */
  if (nat_table.active_entires == 0) {
    return 0;
  }

  /** Check if input interface matches any of the interface in the NAT table */
  struct nat_entry_t *nat_entry = NULL;
  
  /** Check IP header for source and destination */
  struct ip_hdr *iphdr = (struct ip_hdr *)p->payload; /** Ip header */
  u16_t iphdr_hlen = IPH_HL_BYTES(iphdr); /** header length */

  /** Obtain IP header src */
  ip_addr_t iphdr_src;
  ip_addr_copy_from_ip4(iphdr_src, iphdr->src);  
  
  /** Obtain IP header dst */
  ip_addr_t iphdr_dst;
  ip_addr_copy_from_ip4(iphdr_dst, iphdr->dest);

  for(int entry_idx=0; entry_idx < nat_table.active_entires; entry_idx++) {    
    if (iphdr_src.addr == nat_table.nat_entries[entry_idx].src_ip.addr) {
      nat_entry = &nat_table.nat_entries[entry_idx];
      break;
   }
  }

  /** No entry found, continue as normal */
  if (nat_entry == NULL) {
    return 0;
  }


  /** Return if broadcast */
  if (ip_addr_cmp(&iphdr_dst, &ip_addr_broadcast) || ip_addr_cmp(&iphdr_dst, &ip_addr_any)) { 
    return 0;
  }

  /** Addresses do not match, continue as normal */
  if (!ip_addr_cmp(&iphdr_src, &nat_entry->src_ip) || !ip_addr_cmp(&iphdr_dst, &nat_entry->src_gw)) {
    return 0;
  }
  
  /** Overwrite IP header src */
  ip_addr_set(&iphdr_src, &nat_entry->dst_gw);

  ip_addr_copy(iphdr->src, iphdr_src);
  printf("Header source now %s\r\n",ip4addr_ntoa(&iphdr_src));

  /** Overwrite IP header dest */
  ip_addr_set(&iphdr_dst, &nat_entry->dst_ip);
  ip_addr_copy(iphdr->dest, iphdr_dst);
  printf("Header destination now %s\r\n",ip4addr_ntoa(&iphdr_dst));  

  /** Recalculate checksums */
  IPH_CHKSUM_SET(iphdr, 0);
    
  u16_t chksum = inet_chksum(iphdr, iphdr_hlen);
  IPH_CHKSUM_SET(iphdr, chksum);   

  switch (IPH_PROTO(iphdr))
  {
    case IP_PROTO_TCP:
      printf("TCP header ");
      struct tcp_hdr *tcphdr = (struct tcp_hdr *)((u8_t *)iphdr + iphdr_hlen);
      u16_t dst_port = lwip_htons(tcphdr->dest);
      u16_t src_port = lwip_htons(tcphdr->src);
      printf("source port %i, ", src_port);
      printf("destination port %i\r\n", dst_port); 
      if (tcphdr == NULL) {
        printf("short tcp packet\r\n");
        return 0;
      }
      tcphdr->chksum = 0;
      tcphdr->chksum = ip_chksum_pseudo(p, IP_PROTO_TCP, p->tot_len - iphdr_hlen, &iphdr_src, &iphdr_dst);  
      break;
    case IP_PROTO_UDP:
      printf("UDP header ");
      struct udp_hdr *udphdr = (struct udp_hdr *)((u8_t *)iphdr + iphdr_hlen);
      u16_t udp_dst = lwip_htons(udphdr->dest);
      printf(" destined for port %d\r\n", udp_dst); 
      udphdr->chksum = 0;
      udphdr->chksum = ip_chksum_pseudo(p, IP_PROTO_UDP, p->tot_len - iphdr_hlen, &iphdr_src, &iphdr_dst);
      break;
    case IP_PROTO_ICMP:
      printf("ICMP\r\n");
      /** @todo */
      break;
    default:
      break;
  }  

  /** Check that there is room for link layer headers */
  struct pbuf *pp = NULL;
  if (pbuf_header(p, PBUF_LINK_HLEN)) {
    pp = pbuf_alloc(PBUF_LINK, 0, PBUF_RAM);
    if (pp == NULL) {
      printf("Failed to allocate new header buf\r\n");
      pbuf_free(p);
      return 1;
    }
    printf("Pbuf concatenated\r\n");
    pbuf_cat(pp, p);
  } else {
    if(pbuf_header(p, -PBUF_LINK_HLEN)) {
      printf("Failed to restore header\r\n");
      pbuf_free(p);
      return 1;
    } else {
      printf("Pbuf unaltered\r\n");
      pp = p;
    }
  }

  /** Send packet */
  err_t ret = nat_entry->out_if->output(nat_entry->out_if, pp, &iphdr_dst);
  if (ret != ERR_OK) {
    printf("Failed to send packet on itf, ret==%d\r\n", ret);
  }
  else
  {
    printf("Packet sent from %s, ",ip4addr_ntoa(&nat_entry->dst_gw));
    printf("Packet sent to %s\r\n",ip4addr_ntoa(&iphdr_dst));
  }
  pbuf_free(pp);
  return 1;
}

err_t nat_add_entry(struct nat_entry_t *entry)
{
  /** Find a free entry */
  struct nat_entry_t *nat_entry = NULL;
  for(int entry_idx=0; entry_idx < NAT_MAX_ENTRIES; entry_idx++) {
    if (nat_table.nat_entries[entry_idx].in_if == NULL) {
      nat_entry = &nat_table.nat_entries[entry_idx];
      break;
    }
  }
  
  /** No available free entries */
  if (nat_entry == NULL) {
    return ERR_MEM;
  }

  memcpy(nat_entry, entry, sizeof(struct nat_entry_t));
  nat_table.active_entires++;
  return ERR_OK;
}

err_t nat_remove_entry(struct nat_entry_t *entry)
{
  /** @todo */
  return ERR_USE;
}