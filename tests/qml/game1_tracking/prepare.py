# Copy the real component into an isolated qmltestrunner fixture directory.
# Usage: python prepare.py <repository-root> <empty-fixture-directory>
from pathlib import Path
import shutil, sys
repo = Path(sys.argv[1]).resolve()
target = Path(sys.argv[2]).resolve()
source = Path(__file__).resolve().parent
if target.exists() and any(target.iterdir()):
    raise SystemExit("fixture directory must be empty")
target.mkdir(parents=True, exist_ok=True)
for name in ("Arachnel", "GamePoster.qml", "tst_tracking.qml"):
    src = source / name
    dst = target / name
    shutil.copytree(src, dst) if src.is_dir() else shutil.copy2(src, dst)
shutil.copy2(repo / "qml/components/RunningGameBar.qml", target / "RunningGameBar.qml")
