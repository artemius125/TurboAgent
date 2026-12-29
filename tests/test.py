"""Offline agent integration tests. No API key, external network or clipboard required."""
import http.server, json, os, platform, subprocess, tempfile, threading
from pathlib import Path

exe = Path(__file__).resolve().parents[1] / 'turboagent'
apple = platform.system() == 'Darwin'
requests = []
queue = []

def call(name, **args):
    return {'id':'call_'+str(len(batch)), 'type':'function',
            'function':{'name':name,'arguments':json.dumps(args,ensure_ascii=False)}}

def reply(text=None, tools=None):
    msg = {'role':'assistant','content':text}
    if tools: msg['tool_calls']=tools
    return {'choices':[{'message':msg,'finish_reason':'tool_calls' if tools else 'stop'}],
            'usage':{'total_tokens':101}}

class Server(http.server.BaseHTTPRequestHandler):
    def log_message(self,*args): pass
    def do_POST(self):
        requests.append(json.loads(self.rfile.read(int(self.headers['Content-Length']))))
        assert self.headers['Authorization']=='Bearer offline-test'
        resp=queue.pop(0)
        self.send_response(resp if isinstance(resp,int) else 200)
        self.end_headers()
        self.wfile.write(json.dumps(resp).encode())

def run(*args,code=0,stdin='',cwd=None):
    p=subprocess.run([str(exe),*args],cwd=cwd or project,env=env,input=stdin,
                     stdout=subprocess.PIPE,stderr=subprocess.PIPE,encoding='utf-8',timeout=30)
    assert p.returncode==code,(args,p.returncode,p.stdout,p.stderr)
    return p.stdout+p.stderr

with tempfile.TemporaryDirectory() as home, http.server.HTTPServer(('127.0.0.1',0),Server) as server:
    threading.Thread(target=server.serve_forever,daemon=True).start()
    env=dict(os.environ, HOME=home, DEEPSEEK_API_KEY='offline-test',DEEPSEEK_MODEL='deepseek-flash',
             TURBOAGENT_URL='http://127.0.0.1:%s/chat/completions'%server.server_port)
    project=Path(home)/'project'
    project.mkdir()
    (project/'AGENTS.md').write_text('test notes')
    (project/'outside').symlink_to(home)
    batch=[]
    for name,args in [
        ('write',dict(path='note',content='Привет, мир!')),
        ('edit',dict(path='note',old_text='мир',new_text='Mac')),
        ('read',dict(path='note')), ('list',dict(path='.')),
        ('grep',dict(path='.',pattern='Привет')),
        ('bash',dict(command='test -z "$DEEPSEEK_API_KEY" && cat note')),
        ('write',dict(path='../bad',content='x')),
        ('write',dict(path='outside/bad',content='x')),
        ('read',dict(path='/etc/hosts'))]:
        batch.append(call(name,**args))
    if apple: batch.append(call('applescript',script='return 6 * 7'))
    queue.extend([reply(tools=batch),reply('готово\x1b[2J')])
    output=run('--yes','-p','Тест')
    assert 'готово' in output and '\x1b' not in output
    assert (project/'note').read_text(encoding='utf-8')=='Привет, Mac!'
    assert not (Path(home)/'bad').exists()
    assert requests[0]['thinking']=={'type':'disabled'}
    assert 'test notes' in requests[0]['messages'][0]['content']
    assert len(requests[0]['tools'])==(10 if apple else 7)
    results=[m for m in requests[1]['messages'] if m['role']=='tool']
    assert [m['tool_call_id'] for m in results]==[c['id'] for c in batch]
    r=[m['content'] for m in results]
    assert r[2]=='Привет, Mac!' and 'note' in r[3] and 'Привет' in r[4],r
    assert r[5].startswith('exit 0') and 'Mac!' in r[5],r
    assert all(x.startswith('Error') for x in r[6:9]),r
    if apple: assert 'exit 0' in r[-1] and '42' in r[-1],r
    print('PASS tool sequence, UTF-8, subprocess, paths, terminal escapes', '+ AppleScript' if apple else '')
    sessions=list((Path(home)/'.turboagent').glob('*.json'))
    assert len(sessions)==1 and not (sessions[0].stat().st_mode & 0o077)
    queue.append(reply('resumed'))
    run('--resume','-p','next')
    assert requests[-1]['messages'][1]['content']=='Тест'
    run('--resume','-p','next',cwd=home,code=1)
    print('PASS session storage, resume, cwd isolation')
    queue.extend([reply(tools=[call('bash',command='touch bad')]),reply('done')])
    run('--no-save','-p','deny')
    assert 'Denied' in requests[-1]['messages'][-1]['content'] and not (project/'bad').exists()
    queue.extend([401,429,{},reply(tools=[call('bash',command='touch bad')]*2)])
    for i in range(4): run('--no-save','--yes','-p','error',code=1)
    assert not (project/'bad').exists() and not queue
    print('PASS default denial, HTTP errors, malformed replies, duplicate IDs')
    notes=project/'.turboagent-memory.md'
    queue.extend([reply(tools=[call('remember',note='make check')]),reply('done')])
    run('--no-save','--yes','-p','remember')
    assert 'Denied' in requests[-1]['messages'][-1]['content'] and not notes.exists()
    notes.write_text('- make check',encoding='utf-8')
    notes.chmod(0o600)
    queue.append(reply('ok'))
    run('--no-save','-p','memory')
    system=requests[-1]['messages'][0]['content']
    assert '- make check' in system and '/bin/bash' in system
    if apple: assert '/opt/local/bin/curl' in system or not Path('/opt/local/bin/curl').exists()
    assert 'make check' in run('--no-save',stdin='/memory\n')
    print('PASS machine profile, memory injection, no automatic approval')
    server.shutdown()
