import frida, sys, time, os
GAME=r"I:\LocalGames\PGIII Scorched Earth"
exe = sys.argv[1]
JS = r'''
var sent=false;
var timer=setInterval(function(){
  try{ Process.getModuleByName("PG3Rendr.dll"); }catch(e){ return; }
  if(sent) return; sent=true;
  setTimeout(function(){
    var mods=Process.enumerateModules().map(function(m){return m.name+"@"+m.base;});
    send({count:mods.length, mods:mods});
  },1500);
},50);
'''
def on_msg(m,d):
    p=m.get("payload",m)
    if isinstance(p,dict) and "mods" in p:
        print("count",p["count"])
        for x in p["mods"]: print("  ",x)
    else: print("MSG:",p)
pid=frida.spawn([os.path.join(GAME,exe)],cwd=GAME)
s=frida.attach(pid); sc=s.create_script(JS); sc.on('message',on_msg); sc.load(); frida.resume(pid)
time.sleep(4)
try: frida.kill(pid)
except Exception as e: pass
