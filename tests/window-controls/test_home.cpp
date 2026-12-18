#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <pwd.h>
#include <sys/types.h>
#include <unistd.h>

extern "C" int getpwuid_r(uid_t uid, passwd *pwd, char *buffer, size_t size, passwd **result)
{
    const char *home = std::getenv("CUTEFISH_TEST_HOME");
    if (!home || !pwd || !buffer || !result)
        return EINVAL;

    const char *name = "cutefish-window-controls-test";
    const size_t nameSize = std::strlen(name) + 1;
    const size_t homeSize = std::strlen(home) + 1;
    const size_t shellSize = sizeof("/bin/sh");
    if (nameSize + homeSize + shellSize > size)
        return ERANGE;

    char *next = buffer;
    pwd->pw_name = next;
    std::memcpy(next, name, nameSize);
    next += nameSize;
    pwd->pw_dir = next;
    std::memcpy(next, home, homeSize);
    next += homeSize;
    pwd->pw_shell = next;
    std::memcpy(next, "/bin/sh", shellSize);
    pwd->pw_uid = uid;
    pwd->pw_gid = getgid();
    pwd->pw_gecos = const_cast<char*>("");
    pwd->pw_passwd = const_cast<char*>("x");
    *result = pwd;
    return 0;
}
