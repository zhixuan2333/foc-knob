"""Render the V1 drawing with the shared fixed mount drawing script."""
from pathlib import Path
import subprocess
import sys

if __name__ == '__main__':
    subprocess.run([sys.executable, Path(__file__).with_name('fixed_mount_v3_drawing.py'), '--v1'], check=True)
