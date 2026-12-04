"""Run the MainWorld B01 integration check through its established authoring entry point."""
import runpy
from pathlib import Path

runpy.run_path(str(Path(__file__).resolve().parents[1] / "Validation/Verify-MountainDragonPIE.py"), run_name="__main__")
