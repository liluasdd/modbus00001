
#ifndef	_SOCKET_H_
#define	_SOCKET_H_

// #include "stm32f10x.h"
#include "usertype.h"
#include "Types.h"

/*Socket 端口选择，可按自己的习惯定义*/
#define SOCK_TCPS             0
#define SOCK_HUMTEM			  0
#define SOCK_PING			  0
#define SOCK_TCPC             1
#define SOCK_UDPS             2
#define SOCK_WEIBO      	  2
#define SOCK_DHCP             3
#define SOCK_HTTPS            4
#define SOCK_DNS              5
#define SOCK_SMTP             6
#define SOCK_NTP              7
//#define NETBIOS_SOCK    6 //在netbios.c已定义

extern u8 socket(u8 s, u8 protocol, u16 port, u8 flag); // Opens a socket(TCP or UDP or IP_RAW mode)
extern void close(u8 s); // Close socket
extern u8 connect(u8 s, u8 * addr, u16 port); // Establish TCP connection (Active connection)
extern void disconnect(u8 s); // disconnect the connection
extern u8 listen(u8 s);	// Establish TCP connection (Passive connection)
extern u16 send(u8 s, const u8 * buf, u16 len); // Send data (TCP)
extern u16 recv(u8 s, u8 * buf, u16 len);	// Receive data (TCP)
extern u16 sendto(u8 s, const u8 * buf, u16 len, u8 * addr, u16 port); // Send data (UDP/IP RAW)
extern u16 recvfrom(u8 s, u8 * buf, u16 len, u8 * addr, u16  *port); // Receive data (UDP/IP RAW)

#ifdef __MACRAW__
void macraw_open(void);
u16 macraw_send( const u8 * buf, u16 len ); //Send data (MACRAW)
u16 macraw_recv( u8 * buf, u16 len ); //Recv data (MACRAW)
#endif

#endif
/* _SOCKET_H_ */

