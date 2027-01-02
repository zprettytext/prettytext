#!/usr/bin/env python3
# -*- coding: utf-8 -*-
import sys
import re
import os
from pathlib import Path

def get_version_from_header(header_path):
    try:
        with open(header_path, 'r', encoding='utf-8') as f:
            content = f.read()
        
        # Find CLIENT_VERSION definition
        pattern = r'#define CLIENT_VERSION\s+"([\d\.]+)"'
        match = re.search(pattern, content)
        
        if match:
            return match.group(1)
        else:
            return None
    except FileNotFoundError:
        return None
    except Exception as e:
        return None

def increment_build_number(version):
    try:
        parts = version.split('.')
        if len(parts) != 4:
            return None
        
        # Convert build number to integer and increment by 1
        build_number = int(parts[3]) + 1
        new_version = f"{parts[0]}.{parts[1]}.{parts[2]}.{build_number}"
        
        return new_version
    except ValueError:
        return None

def main():
    version_header_path = Path(__file__).resolve().parents[1] / "include" / "PrettyUtils" / "PrettyVersion.h"
    current_version = get_version_from_header(version_header_path)
    if current_version is None:
        return 1
    
    version = increment_build_number(current_version)
    if version is None:
        return 1
    
    print(version)
    return 0
  
if __name__ == "__main__":
    sys.exit(main()) 