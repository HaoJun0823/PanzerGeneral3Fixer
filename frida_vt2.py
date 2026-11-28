import frida, sys, time, os
GAME=r"I:\LocalGames\PGIII Scorched Earth"
exe = sys.argv[1] if len(sys.argv)>1 else "PG3-1.exe"
JS = r'''
var done=false;
var timer=setInterval(function(){
  var d=null; try{d=Process.getModuleByName("DDRAW.dll");}catch(e){}
  if(!d) return; clearInterval(timer);
  var cr=d.getExportByName("DirectDrawCreate");
  Interceptor.attach(cr,{onEnter:function(a){this.out=a[1];},onLeave:function(r){
    if(r.toInt32()!==0||done) return; done=true;
    var obj=this.out.readPointer();
    var vt=obj.readPointer();
    var origEnum=vt.add(8*4).readPointer();
    var origSet=vt.add(21*4).readPointer();
    send({msg:"vt",vt:vt.toString(),enum:origEnum.toString(),set:origSet.toString()});
    var enumCb=new NativeCallback(function(self,flags,surf,cb,ctx){
      send({fn:"EnumDisplayModes", flags:flags.toInt32(), cb:cb.toString()});
      return 0;
    },'int',['pointer','uint32','pointer','pointer','pointer']);
    var setCb=new NativeCallback(function(self,w,h,bpp,flags,refresh){
      send({fn:"SetDisplayMode", w:w.toInt32(), h:h.toInt32(), bpp:bpp.toInt32(), flags:flags.toInt32(), refresh:refresh.toInt32()});
      return 0;
    },'int',['pointer','uint32','uint32','uint32','uint32','uint32']);
    Memory.protect(vt, 0x100, 'rwx');
    vt.add(8*4).writePointer(enumCb);
    vt.add(21*4).writePointer(setCb);
  }});
},50);
'''
def on_msg(m,d): print("MSG:",m.get("payload",m),flush=True)
pid=frida.spawn([os.path.join(GAME,exe)],cwd=GAME)
s=frida.attach(pid); sc=s.create_script(JS); sc.on('message',on_msg); sc.load(); frida.resume(pid)
time.sleep(6)
try: frida.kill(pid)
except Exception as e: print("kill",e)
