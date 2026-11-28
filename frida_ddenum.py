import frida, sys, time, os
GAME=r"I:\LocalGames\PGIII Scorched Earth"
exe = sys.argv[1]
JS = r'''
var done=false;
var timer=setInterval(function(){
  var d=null; try{d=Process.getModuleByName("DDRAW.dll");}catch(e){}
  if(!d) return; clearInterval(timer);
  var enumA=d.getExportByName("DirectDrawEnumerateA");
  Interceptor.attach(enumA,{onEnter:function(a){
    send({fn:"DirectDrawEnumerateA", lpCallback:a[0].toString(), ctx:a[1].toString()});
    var cb=a[0];
    Interceptor.attach(cb,{onEnter:function(b){
      var g=b[0], desc=b[1], name=b[2], ctx2=b[3];
      var s1="",s2="";
      try{ s1=desc.readUtf16String()||""; }catch(e){}
      try{ s2=name.readUtf16String()||""; }catch(e){}
      send({cb:"driver", guid:g.toString(), desc:s1, name:s2, ctx:ctx2.toString()});
    }});
  }});
  var cr=d.getExportByName("DirectDrawCreate");
  Interceptor.attach(cr,{onEnter:function(a){ send({fn:"DirectDrawCreate", guid:a[0].isNull()?"NULL":a[0].toString(), outer:a[1].toString()}); }});
},50);
'''
def on_msg(m,d): print("MSG:",m.get("payload",m),flush=True)
pid=frida.spawn([os.path.join(GAME,exe)],cwd=GAME)
s=frida.attach(pid); sc=s.create_script(JS); sc.on('message',on_msg); sc.load(); frida.resume(pid)
time.sleep(5)
try: frida.kill(pid)
except Exception as e: print("kill",e)
