import frida, sys, time, os
GAME=r"I:\LocalGames\PGIII Scorched Earth"
exe = sys.argv[1] if len(sys.argv)>1 else "PG3-1.exe"
JS = r'''
var timer=setInterval(function(){
  var m=null; try{m=Process.getModuleByName("PG3Rendr.dll");}catch(e){}
  if(!m) return; clearInterval(timer);
  var b=m.base;
  function mark(off,name){ try{ Interceptor.attach(b.add(off),{onEnter:function(){ send({hit:name}); }}); }catch(e){ send({err:name,e:e.message}); } }
  mark(0xed5fa,"not-supported-branch");
  mark(0xed63f,"setmode-failed-branch");
  mark(0xed698,"setmode-ok");
  mark(0xed5bd,"after-cooplevel");
  mark(0xed62b,"lookup-found");
  Interceptor.attach(b.add(0xed560),{onEnter:function(a){
     var t=this.context.ecx; this.t=t;
     var lst=t.add(0x308).readPointer(); this.lst=lst;
     send({fn:"ed560", cooplevel_src_this0:t.readPointer().toString(), this10:t.add(0x10).readPointer().toString(), mlist:lst.toString()});
  },onLeave:function(r){ send({fn:"ed560-ret",ret:r.toInt32()}); }});
},50);
'''
def on_msg(m,d): print("MSG:",m.get("payload",m),flush=True)
pid=frida.spawn([os.path.join(GAME,exe)],cwd=GAME)
s=frida.attach(pid); sc=s.create_script(JS); sc.on('message',on_msg); sc.load(); frida.resume(pid)
time.sleep(6)
try: frida.kill(pid)
except Exception as e: print("kill",e)
