"""Locate the data assembly from the US split."""
from pathlib import Path

US_DATA_DIR = Path("asm/data")


def us_extract_files(conker):
    """The US split writes directly to asm/data. Other regions have their own asm roots."""
    return sorted((Path(conker) / US_DATA_DIR).rglob("*.s"))
