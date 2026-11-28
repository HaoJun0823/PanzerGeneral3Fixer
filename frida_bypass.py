import frida, sys, time, os
GAME=r"I:\LocalGames\PGIII Scorched Earth"
exe = sys.argv[1] if len(sys.argv)>1 else "PG3-1.exe"
JS = r'''
var timer=setInterval(function(){
  var m=null; try{m=Process.getModuleByName("PG3Rendr.dll");}catch(e){}
  if(!m) return; clearInterval(timer);
  var b=m.base;
  // 0x100ed5fa: MOV EDX, imm32 -> JMP 0x100ed62b
  var target=b.add(0xed62b), at=b.add(0xed5fa);
  var rel=target.sub(at.add(5)).toInt32();
  var patch=ptr("0xE9").toMatchPattern ? null : null;
  var buf=[0xE9, rel&0xff, (rel>>8)&0xff, (rel>>16)&0xff, (rel>>24)&0xff];
  Memory.protect(at, 8, 'rwx');
  at.writeByteArray(buf);
  send({patched:"bypass-mode-check", at:at.toString(), bytes:buf});
  Interceptor.attach(b.add(0xed560),{onEnter:function(a){
     var esp=this.context.esp; send({req:[esp.add(4).readS32(),esp.add(8).readS32(),esp.add(12).readS32()]});
  },onLeave:function(r){ send({ret:r.toInt32()}); }});
},50);
'''
def on_msg(m,d): print("MSG:",m.get("payload",m),flush=True)
pid=frida.spawn([os.path.join(GAME,exe)],cwd=GAME)
s=frida.attach(pid); sc=s.create_script(JS); sc.on('message',on_msg); sc.load(); frida.resume(pid)
time.sleep(14)
from PIL import ImageGrab
ImageGrab.grab().save(r"G:\Projects\PanzerGeneral3Fixer\bypass-14s.png")
try: frida.kill(pid)
except Exception as e: print("kill",e)
