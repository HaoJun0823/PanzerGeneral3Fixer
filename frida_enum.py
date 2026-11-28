import frida, sys, time, os
GAME=r"I:\LocalGames\PGIII Scorched Earth"
exe = sys.argv[1] if len(sys.argv)>1 else "PG3-1.exe"
JS = r'''
var done=false;
var timer=setInterval(function(){
  var r=null; try{r=Process.getModuleByName("PG3Rendr.dll");}catch(e){}
  var d=null; try{d=Process.getModuleByName("DDRAW.dll");}catch(e){}
  if(!r||!d) return; clearInterval(timer);
  var p=r.findExportByName("DirectDrawCreate");
  send({msg:"ddraw base", d:d.base.toString(), rendr:r.base.toString()});
  Interceptor.attach(d.base.add(0), {}); // noop
  var ddEnum=null;
  try{ ddEnum=d.getExportByName("DirectDrawEnumerateA"); }catch(e){ send({msg:"no enum exp"}); }
  if(ddEnum) Interceptor.attach(ddEnum,{onEnter:function(a){ send({fn:"DirectDrawEnumerateA", cb:a[0].toString()}); }});
  var ddCreate = d.getExportByName("DirectDrawCreate");
  Interceptor.attach(ddCreate,{onEnter:function(a){ send({fn:"DirectDrawCreate", guid:a[0].toString()}); }});
  // log DirectDrawEnumerateExA too
  try{ var ex=d.getExportByName("DirectDrawEnumerateExA");
    Interceptor.attach(ex,{onEnter:function(a){ send({fn:"DirectDrawEnumerateExA", flags:a[1].toInt32()}); }});
  }catch(e){}
},50);
'''
def on_msg(m,d): print("MSG:",m.get("payload",m),flush=True)
pid=frida.spawn([os.path.join(GAME,exe)],cwd=GAME)
s=frida.attach(pid); sc=s.create_script(JS); sc.on('message',on_msg); sc.load(); frida.resume(pid)
time.sleep(6)
try: frida.kill(pid)
except Exception as e: print("kill",e)
