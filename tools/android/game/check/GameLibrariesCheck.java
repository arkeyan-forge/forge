import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.util.Arrays;

// The game's activity loads libgame.so alone: SDL is linked into it, and the game's APK holds no other library (#460).
// Run on the compiled classes, Android's stubs on the class path: the activity is made without its constructor.
public class GameLibrariesCheck {
    public static void main(String[] args) throws Exception {
        Field field = Class.forName("sun.misc.Unsafe").getDeclaredField("theUnsafe");
        field.setAccessible(true);
        Object unsafe = field.get(null);
        Class<?> game = Class.forName("org.arkeyan.game.GameActivity");
        Object activity = unsafe.getClass().getMethod("allocateInstance", Class.class).invoke(unsafe, game);
        Method method = null;
        for (Class<?> type = game; method == null && type != null; type = type.getSuperclass()) {
            try {
                method = type.getDeclaredMethod("getLibraries");
            } catch (NoSuchMethodException next) {
            }
        }
        method.setAccessible(true);
        String[] libraries = (String[]) method.invoke(activity);
        if (!Arrays.equals(libraries, new String[] { "game" })) {
            System.err.println("error: GameActivity loads " + Arrays.toString(libraries) + ", not libgame.so alone");
            System.exit(1);
        }
        System.out.println("game libraries: libgame.so");
    }
}
