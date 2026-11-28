import frida, sys, time, os
GAME=r"I:\LocalGames\PGIII Scorched Earth"
exe = sys.argv[1] if len(sys.argv)>1 else "PG3-1.1-crack.exe"
JS = r'''
var installed = false;
var timer = setInterval(function() {
  var m = null;
  try { m = Process.getModuleByName("PG3Rendr.dll"); } catch(e) {}
  if (!m) return;
  clearInterval(timer); installed = true;
  var base = m.base;
  send({msg:"base", base: base.toString()});
  Interceptor.attach(base.add(0xed560), { onEnter: function(a) {
      var c=this.context, esp=c.esp;
      send({fn:"ed560", thisp:c.ecx.toString(), w:esp.add(4).readS32(), h:esp.add(8).readS32(), bpp:esp.add(12).readS32(), mlist:c.ecx.add(0x308).readPointer().toString()});
  }});
  Interceptor.attach(base.add(0xf4f60), { onEnter: function(a) {
      var c=this.context, p=c.esp.add(4).readPointer(), arr=[];
      for (var i=0;i<8;i++) arr.push(p.add(i*4).readS32());
      send({fn:"f4f60", thisp:c.ecx.toString(), param:arr});
  }});
  Interceptor.attach(base.add(0xf4680), { onEnter: function(){ send({fn:"f4680"}); }});
  Interceptor.attach(base.add(0xf4820), { onEnter: function(){ send({fn:"f4820"}); }});
}, 50);
'''
def on_msg(m,d):
    print("MSG:", m.get("payload", m), flush=True)
pid = frida.spawn([os.path.join(GAME, exe)], cwd=GAME)
s = frida.attach(pid)
sc = s.create_script(JS)
sc.on('message', on_msg)
sc.load()
frida.resume(pid)
time.sleep(6)
try: frida.kill(pid)
except Exception as e: print("kill",e)
