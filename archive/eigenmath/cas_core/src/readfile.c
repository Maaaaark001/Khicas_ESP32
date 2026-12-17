char *
readfile(char *filename)
{
	// PORT: file access goes through the platform layer (littlefs on the calculator).
	return cas_port_read_file(filename);
}
