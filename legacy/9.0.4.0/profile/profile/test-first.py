from pathlib import Path as P
import os,subprocess,urllib.parse,uuid,tempfile,shutil
def setup_test():
    with tempfile.TemporaryDirectory(dir='.') as tmp:
        root=P(tmp)
        (root/'etc/config').mkdir(parents=True)
        (root/'tmp').mkdir()
        token=str(uuid.uuid4())
        (root/'tmp/.setup-token').write_text(token+'\n')
        shadow=root/'etc/shadow'
        rpc=root/'etc/config/rpcd'
        shadow.write_text("root:!::0:99999:7:::\nuser:!::0:99999:7:::\n")
        def request(code,raw=None):
            env=os.environ.copy()
            env.update(REQUEST_METHOD='GET' if raw is None else 'POST',
                       CONTENT_LENGTH=str(len(raw or b'')),CONTENT_TYPE='application/x-www-form-urlencoded')
            data=subprocess.check_output(['qemu-mips-static','-L',str(P('dhcp').resolve()),'../test-cgi'],
                                          cwd=tmp,env=env,input=raw or b'',timeout=25)
            assert data.startswith(f'Status: {code} '.encode()),data[:40]
            return data
        new='Lab! ' + str(uuid.uuid4())+'#&+'
        def body(t=token,a='password',b=new,c=new):
            return urllib.parse.urlencode(dict(t=t,a=a,b=b,c=c)).encode()
        assert token.encode() in request(200)
        for form,code in [(body(a=''),403),(body(a='other'),403),(body(t='incorrect'),403),
                     (body(c='different'),400),(body(b='password',c='password'),400),(body()+b'&a=password',403),
                     (body()+b'%00',403),(body()+b'%',403),(b'x'*5000,400)]:
            request(code,form)
            assert not rpc.exists() and shadow.read_text().startswith('root:!:')
        assert new.encode() not in request(200,body())
        assert "'$p$root'" in rpc.read_text() and rpc.stat().st_mode & 0o777 == 0o600
        value=shadow.read_text().split(':')[1]
        assert value.startswith('$6$') and new not in value and 'user:!::' in shadow.read_text()
        check=subprocess.check_output(['openssl','passwd','-6','-salt',value.split('$')[2],'-stdin'],input=(new+'\n').encode())
        assert check.decode().strip()==value
        request(409,body());request(409)
        assert not (root/'tmp/.setup-token').exists()
        assert shadow.read_text().split(':')[1]==value
        print('PASS CGI GET+9 invalid requests+provision+replay+hash+permissions')
if __name__=='__main__':setup_test()
