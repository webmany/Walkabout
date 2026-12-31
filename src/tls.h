#ifndef BB_TLS_H
#define BB_TLS_H

/* Secure connections (https://) through AmiSSL. AmiSSL is opened the
   first time it is needed, so Walkabout runs without it; built without
   the AmiSSL SDK (NO_AMISSL), these always fail with a message. */

typedef struct Tls Tls;

/* Is AmiSSL there? On failure 'err' says what to install. */
int  tls_available(char *err, int errlen);

/* Start TLS on a connected socket, checking the server's certificate
   against AmiSSL:Certs and 'host'. NULL on failure, with 'err' saying
   why (in words for the status line and error page). */
Tls *tls_start(long sock, const char *host, char *err, int errlen);

/* Like send() and recv(): bytes moved, 0 at the end, -1 on an error. */
long tls_send(Tls *t, const char *buf, long len);
long tls_recv(Tls *t, char *buf, long len);

/* Shut the connection down and free it (the socket is left open). */
void tls_end(Tls *t);

/* "TLSv1.3, AES(256)" for the page info, or "" */
const char *tls_cipher(Tls *t);

/* Did the last tls_start fail on the certificate? If so, which host. */
int  tls_cert_problem(char *host, int len);

/* Open this host's pages even though its certificate failed (until quit). */
void tls_allow(const char *host);

/* The user said no to this host's certificate: don't ask again (until quit). */
void tls_decline(const char *host);
int  tls_declined(const char *host);

/* At exit. */
void tls_cleanup(void);

#endif
