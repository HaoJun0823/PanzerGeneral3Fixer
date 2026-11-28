import frida, sys, time, os
GAME=r"I:\LocalGames\PGIII Scorched Earth"
exe = sys.argv[1]
JS = r'''
var timer=setInterval(function(){
  var m=null; try{m=Process.getModuleByName("PG3Rendr.dll");}catch(e){}
  if(!m) return; clearInterval(timer);
  var b=m.base;
  Interceptor.attach(b.add(0xed560),{onEnter:function(a){
    var t=this.context.ecx, lst=t.add(0x308).readPointer();
    var out=[], e=lst.add(0xc).readPointer().add(4).readPointer(), n=0;
    while(!e.isNull() && n<400){ var mo=e.readPointer(); out.push(mo.readS32()+","+mo.add(4).readS32()+","+mo.add(8).readS32()); e=e.add(4).readPointer(); n++; }
    var c16=out.filter(function(s){return s.split(",")[2]==="16";}).length;
    var c8=out.filter(function(s){return s.split(",")[2]==="8";}).length;
    send({fn:"ed560", total:out.length, bpp16:c16, bpp8:c8, first5:out.slice(0,5), last5:out.slice(-5)});
  }});
},50);
'''
def on_msg(m,d): print("MSG:",m.get("payload",m),flush=True)
pid=frida.spawn([os.path.join(GAME,exe)],cwd=GAME)
s=frida.attach(pid); sc=s.create_script(JS); sc.on('message',on_msg); sc.load(); frida.resume(pid)
time.sleep(5)
try: frida.kill(pid)
except Exception as e: print("kill",e)
