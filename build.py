from pathlib import Path
import os, subprocess, concurrent.futures, sys
base=Path(__file__).resolve().parent
zig=os.environ.get('ZIG','zig')
os.chdir(base/'source')
Path('build').mkdir(exist_ok=True)
subprocess.run([zig,'dlltool','-m','i386:x86-64','-d','sdk/vicehook/ViceHook.def','-l','build/ViceHook.lib'],check=True)
common=[str(zig),'c++','-target','x86_64-windows-gnu','-std=c++20','-fms-extensions','-DWIN32_LEAN_AND_MEAN','-DNOMINMAX','-O2','-g0','-D_CRT_SECURE_NO_WARNINGS','-Isdk/vicehook/inc','-Isrc']
def compile_unit(src):
    obj=Path('build',src.stem+'.obj')
    if obj.exists() and obj.stat().st_mtime>src.stat().st_mtime: return True
    log=obj.with_suffix('.log')
    with log.open('wb') as out:
        args=common if src.parent.name=='engine' or src.stem=='police_air' else [arg if arg!='-std=c++20' else '-std=c++17' for arg in common if arg not in ('-fms-extensions','-DWIN32_LEAN_AND_MEAN','-DNOMINMAX')]
        res=subprocess.run(args+['-c',str(src),'-o',str(obj)], stdout=out,stderr=subprocess.STDOUT)
    if res.returncode:
        print(src,log.read_text(errors='replace')[:660],flush=True)
        return False
    print('compiled',src.stem,flush=True)
    return True
sources=sorted(Path('engine').glob('*.cpp'))
if '--engine' not in sys.argv:sources += sorted(Path('src').glob('*.cpp'))
if '--others' in sys.argv:
    sources=[s for s in sources if s.stem!='callouts']
with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
    ok=list(pool.map(compile_unit,sources))
if not all(ok):sys.exit(1)
if '--others' in sys.argv or '--engine' in sys.argv:sys.exit()
objs=[str(Path('build',s.stem+'.obj')) for s in sources]
subprocess.run(common+['-shared','-static','-s',*objs,'build/ViceHook.lib','-luser32','-lwinmm','-lole32','-lwinhttp','-lshell32','-lpsapi','-lwindowscodecs','-luuid','-o','build/LPDFR.asi'],check=True)
print('linked',len(objs),'units')

