import frida, sys, time, os
GAME=r"I:\LocalGames\PGIII Scorched Earth"
exe = sys.argv[1]
JS = r'''
var timer=setInterval(function(){
  var d=null; try{d=Process.getModuleByName("DDRAW.dll");}catch(e){}
  if(!d) return; clearInterval(timer);
  var cr=d.getExportByName("DirectDrawCreate");
  var seen={};
  Interceptor.attach(cr,{onEnter:function(a){ this.out=a[1]; }, onLeave:function(r){
    if(r.toInt32()!==0) return;
    var obj=this.out.readPointer();
    var vt=obj.readPointer();
    var key=vt.toString();
    if(seen[key]) return; seen[key]=1;
    send({msg:"ddraw vt", vt:key});
    // EnumDisplayModes = vtable idx 8
    var fn=vt.add(8*4).readPointer();
    send({msg:"EnumDisplayModes fn", fn:fn.toString()});
    try{
      Interceptor.attach(fn,{onEnter:function(b){
        send({em:"EnumDisplayModes", cb:b[1].toString(), surf:b[2].toString()});
        var cb=b[1];
        if(cb.isNull()) return;
        Interceptor.attach(cb,{onEnter:function(c){
          var sd=c[0], ctx=c[1];
          var w=sd.add(8).readS32(), h=sd.add(12).readS32();
          var bpp=sd.add(0x6c).readS32();
          send({em:"mode", w:w, h:h, bpp:bpp});
        }, onLeave:function(rv){ /* rv is the callback's return */ }});
      }});
    }catch(e){ send({msg:"attach fail", e:e.message}); }
  }});
},50);
'''
def on_msg(m,d): print("MSG:",m.get("payload",m),flush=True)
pid=frida.spawn([os.path.join(GAME,exe)],cwd=GAME)
s=frida.attach(pid); sc=s.create_script(JS); sc.on('message',on_msg); sc.load(); frida.resume(pid)
time.sleep(5)
try: frida.kill(pid)
except Exception as e: print("kill",e)
