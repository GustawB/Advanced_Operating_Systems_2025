 # Gustaw B's solution of the first task for ZSO classes (https://students.mimuw.edu.pl/ZSO/PUBLIC-SO/2024-2025/z1_elf/index-en.html)
 
## About the solution:
I think there is not much to say about the structure itself; I use the LIEF lib to extract the ELF file's structure
information and store it in my custom containers. Then, I translate and compile the code into the x86 INTEL assembly.
Finally, I use struct library, which lets me fairly easy write compiled code and other ELF structures into the
final ELF file. Struct is nice because my compiled code is in form of lists of ints (which proved useful in some
scenarios), and struct lets me write them into the file as bytes. And its way of passing the info about sizes
of different fields (reminds me of regexes) worked well when used for translation of specific fields of e.g.
SYMTAB entries.

Few things that I wanted mention here:
1. Global vars: I use a lot of mappings in order to prevent O(n^2) complexity in some places (speed-memory tradeoff).
If it was C/C++, I would use static/namespaces, but here "__" must suffice. I was thinking about one big
context wrapper, but decided to leave it as is.
2. Jumps: he most "complicated" logic here is related to jumps; I decided to simulate a linker, and first I just go through
code and if I encounter a jump, I translate it as a jump to 0x7FFFFFFF. Then, in the second pass, I go through
those gaps and fill them with proper addresses (I need the first pass to map ARM64 addresses to x86 ones).
This leads to:
3. Jumps compilation: keystone, when it sees 8bit adress, uses short jumps, (2 bytes total), while I treat every jump
as a "long" one (5 bytes total). Hence, parse_jmps() function has logic to manually parse (and possibly extend)
the jump address to something that can be written into the final file.

## Usage:
To run this code on VM, you need to:
1. Move converter and requirements.txt files to the VM (I placed them in the hshare dir).
2. Create and activate python venv (this project was created with Python 3.12.2).
3. Install requirements from requirements.txt.
4. Give the converter file rights for executing (I usually go with chmod u+x).
5. And now converter should be ready to use.