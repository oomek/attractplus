"""Verify download-only mode and temporary payload cleanup on loopback."""
from pathlib import Path
import hashlib, http.server, os, socket, socketserver, struct, subprocess, tempfile, threading, time, sys
from urllib.parse import urlsplit, parse_qs
from wizzard_torrent_smoke import bencode
PIECE=16*1024
long_dirs=[b"long-"+b"a"*100, b"directory-"+b"b"*100]
first_member="fixture/"+"/".join(part.decode() for part in long_dirs)+"/0.zip"
data=[hashlib.shake_128(bytes([i])).digest(PIECE) for i in range(3)]
info={b'name':b'fixture',b'private':1,b'piece length':PIECE,b'pieces':b''.join(hashlib.sha1(d).digest() for d in data),
    b'files':[
        {b'path':long_dirs+[b'0.zip'],b'length':PIECE//4},
        {b'path':[b'unselected.bin'],b'length':PIECE*3//4},
        {b'path':[b'1.zip'],b'length':PIECE},
        {b'path':[b'2.zip'],b'length':PIECE}]}
digest=hashlib.sha1(bencode(info)).digest()

def read(s,n):
    out=b''
    while len(out)<n:
        chunk=s.recv(n-len(out))
        if not chunk: raise EOFError
        out+=chunk
    return out
def handshake(s,id): s.sendall(b'\x13BitTorrent protocol'+bytes(8)+digest+id.ljust(20,b'-'))
def pack(s,i,p=b''): s.sendall(struct.pack('>IB',1+len(p),i)+p)
def unpack(s):
    n,=struct.unpack('>I',read(s,4))
    return read(s,n)
def validate(s): assert read(s,68)[28:48]==digest

class Seed(socketserver.BaseRequestHandler):
    def handle(self):
        self.server.connections+=1
        index=self.server.connections
        s=self.request; s.settimeout(9)
        try:
            validate(s); handshake(s,b'-SY1000-seeder')
            pack(s,5,b'\xe0'); pack(s,1)
            pack(s,2)
            while True:
                m=unpack(s)
                if m and m[0] == 1:
                    self.server.unchokes.append(index)
                    pack(s,6,struct.pack('>III',0,0,PIECE))
                if m and m[0] == 7:
                    self.server.uploaded.append(len(m)-9)
                if not m or m[0]!=6: continue
                p,o,n=struct.unpack('>III',m[1:])
                self.server.requests.append((index,p))
                pack(s,7,struct.pack('>II',p,o)+data[p][o:o+n])
        except (EOFError,OSError): pass

class Tracker(http.server.BaseHTTPRequestHandler):
    def log_message(self,*_): pass
    def do_GET(self):
        route=urlsplit(self.path)
        if route.path=='/test.torrent': body=self.server.torrent
        else:
            q=parse_qs(route.query)
            self.server.events.append(q.get('event', ['regular'])[0])
            if q.get('event')!=['stopped'] and not self.server.am_port:
                self.server.am_port=int(q['port'][0]); self.server.announced.set()
                time.sleep(.85)
            body=bencode({b'interval':600,b'peers':socket.inet_aton('127.0.0.2')+struct.pack('>H',self.server.seed_port)})
        self.send_response(200); self.send_header('Content-Length',str(len(body))); self.end_headers()
        self.wfile.write(body)

wizard=r'''
local a = fe.wizzard.torrent
if (a.rawin("seeding_status")) throw "Obsolete seeding API still exposed"
local w = {request=a.fetch("URL"), job=null, bytes=null, phase=0, started=0, next=0, ready_at=null}
function wizzard_tick(ms)
{
    if (w.phase == 3) return
    if (w.request != null)
    {
        local reply = a.fetch_status(w.request)
        if (reply.state == "loading") return
        if (reply.state != "ready") throw reply.error
        a.fetch_close(w.request)
        w.request = null
        w.bytes = reply.bytes
        w.started = ms
        w.job = a.start(w.bytes, ["FIRST_MEMBER"], "HASH")
    }
    if (w.phase == 1)
    {
        if (ms < w.next) return
        w.started = ms
        w.job = a.start(w.bytes, ["fixture/1.zip"], "HASH")
        w.phase = 2
    }
    local reply = a.status(w.job)
    if (reply.state == "error") throw reply.error
    if (reply.state != "ready") return
    if (reply.files.len() != 1 || reply.files[0].received != (w.phase == 0 ? 4096 : 16384))
        throw "Unexpected file progress"
    if (w.ready_at == null) w.ready_at = ms
    if (ms - w.ready_at < 650) return
    w.ready_at = null
    a.publish(w.job, w.phase == 0 ? "FIRST_MEMBER" : "fixture/1.zip", "torrent-fixture",
        w.phase == 0 ? "First" : "Second", ".zip")
    a.close(w.job)
    fe.log("PEER_RESULT "+w.phase+" "+(ms-w.started)+"ms")
    w.phase = w.phase == 0 ? 1 : 3
    w.next = ms + 400
}
'''
class Tcp(socketserver.ThreadingTCPServer):
    daemon_threads=True


def test(exe):
    with tempfile.TemporaryDirectory(prefix='am-peer-smoke-') as tmp, Tcp(('127.0.0.2',0),Seed) as seed, http.server.ThreadingHTTPServer(('127.0.0.1',0),Tracker) as tracker:
        seed.connections=0; seed.requests=[]; seed.unchokes=[]; seed.uploaded=[]
        tracker.seed_port=seed.server_address[1]; tracker.am_port=None; tracker.announced=threading.Event()
        tracker.events=[]
        base=f'http://127.0.0.1:{tracker.server_port}'
        tracker.torrent=bencode({b'info':info,b'announce':(base+'/announce').encode()})
        for srv in (seed,tracker): threading.Thread(target=srv.serve_forever,daemon=True).start()
        p=Path(tmp); profile=p/'profile'; c=profile/'user'/'config'; c.mkdir(parents=True); (c/'attract.cfg').write_text('# test')
        roms=p/'roms'; roms.mkdir()
        scratch=p/'scratch'; scratch.mkdir()
        script=p/'Smoke.nut'
        script.write_text(wizard.replace('URL',base+'/test.torrent').replace('HASH',digest.hex()).replace('FIRST_MEMBER',first_member))
        env=os.environ.copy()
        env.update(TMP=str(scratch), TEMP=str(scratch), TMPDIR=str(scratch))
        command=[str(exe),str(profile),str(roms),str(script)]
        try:
            with subprocess.Popen([*command, "--two-transfers"], env=env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True) as proc:
                deadline=time.monotonic()+16
                while not (roms/'Second.zip').is_file() and proc.poll() is None and time.monotonic()<deadline:
                    time.sleep(.05)
                while list(scratch.glob('attractplus-torrent-*/*')) and proc.poll() is None and time.monotonic()<deadline:
                    time.sleep(.05)
                installed_while_running = (roms/'Second.zip').is_file() and proc.poll() is None
                remaining = list(scratch.glob('attractplus-torrent-*/*'))
                stdout,stderr=proc.communicate(timeout=12)
                print(stdout,stderr,flush=True)
                assert installed_while_running, (tracker.events, seed.requests, 'Transfers did not finish during the wizard session')
                assert not remaining, (remaining, 'Closed job retained payload while wizard was still open')
                assert proc.returncode==0 and 'PEER_RESULT 2 ' in stdout
            assert not list(scratch.glob('attractplus-torrent-*'))
            assert not (profile/'user'/'cache'/'wizzard-torrent').exists()
            assert seed.requests==[(1,0),(2,1)],seed.requests
            assert not seed.unchokes and not seed.uploaded,(seed.unchokes,seed.uploaded)
            assert (roms/'First.zip').read_bytes()==data[0][:PIECE//4]
            assert (roms/'Second.zip').read_bytes()==data[1]
            tracker.events.clear()
            script.write_text('fe.log("DOWNLOAD_ONLY_RESTART")')
            result=subprocess.run(command,env=env,capture_output=True,text=True,timeout=18)
            assert result.returncode==0 and 'DOWNLOAD_ONLY_RESTART' in result.stdout,result.stdout
            assert not tracker.events,tracker.events
        finally:
            seed.shutdown(); tracker.shutdown()

if __name__ == '__main__':
    test(Path(sys.argv[1]).resolve())
    print('WIZZARD_TORRENT_PEER_PASS')
