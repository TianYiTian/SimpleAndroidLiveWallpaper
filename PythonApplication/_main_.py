from MyQtUI import show_window
import faulthandler

if __name__ == "__main__":
    faulthandler.enable(all_threads=True)
    show_window()