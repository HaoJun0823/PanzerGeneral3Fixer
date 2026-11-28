import frida, sys, time, os
GAME=r"I:\LocalGames\PGIII Scorched Earth"
exe = sys.argv[1] if len(sys.argv)>1 else "PG3-1.exe"
FIXBPP = int(sys.argv[2]) if len(sys.argv)>2 else 32
JS = r'''
var FIX=%d;
var timer=setInterval(function(){
  var m=null; try{m=Process.getModuleByName("PG3Rendr.dll");}catch(e){}
  if(!m) return; clearInterval(timer);
  var base=m.base;
  Interceptor.attach(base.add(0xed560),{onEnter:function(a){
    var esp=this.context.esp;
    var w=esp.add(4).readS32(), h=esp.add(8).readS32(), b=esp.add(12).readS32();
    send({fn:"ed560",w:w,h:h,bpp:b});
    if(b!==FIX){ esp.add(12).writeS32(FIX); send({patched:true,from:b,to:FIX}); }
  }});
  Interceptor.attach(base.add(0xf4f60),{onLeave:function(r){ send({fn:"f4f60-ret",ret:r.toInt32()}); }});
},50);
''' % FIXBPP
def on_msg(m,d): print("MSG:",m.get("payload",m),flush=True)
pid=frida.spawn([os.path.join(GAME,exe)],cwd=GAME)
s=frida.attach(pid); sc=s.create_script(JS); sc.on('message',on_msg); sc.load(); frida.resume(pid)
time.sleep(12)
from PIL import ImageGrab
ImageGrab.grab().save(r"G:\Projects\PanzerGeneral3Fixer\force32-shot.png")
try: frida.kill(pid)
except Exception as e: print("kill",e)
