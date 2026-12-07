// The other end of the TLS measurement (firmware/ with MEASURE_TLS):
// a TLS server that answers every line with "pong". The certificate is a
// self-signed P-256 one that measure.sh makes and builds into the
// firmware, as a device would pin the certificate of its own server.
//
//   node tls-server.mjs <key.pem> <cert.pem> [port]
import fs from 'node:fs';
import tls from 'node:tls';

const [keyFile, certFile, port = '8443'] = process.argv.slice(2);
const server = tls.createServer({
  key: fs.readFileSync(keyFile),
  cert: fs.readFileSync(certFile),
  minVersion: 'TLSv1.2',
}, (socket) => {
  console.log(`tls: ${socket.getProtocol()} ${socket.getCipher().name} from ${socket.remoteAddress}`);
  socket.on('data', () => socket.write('pong\n'));
  socket.on('error', () => {});
});
server.on('tlsClientError', (err) => console.log(`tls: refused, ${err.message}`));
server.listen(Number(port), '0.0.0.0', () => console.log(`tls: listening on ${port}`));
