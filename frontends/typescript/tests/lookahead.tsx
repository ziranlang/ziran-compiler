import { print } from "ziran";

function view(selected: number, installed: boolean, live: boolean) {
  return selected < 0 ? undefined : (
    <div>
      {installed ? (
        live ? undefined : (
          <button
            onClick={() => {
              if (live) {
                return;
              }
            }}
          >
            Text / slash ( ) [ ]{/[\x41\/)]/.test("/") ? "yes" : "no"}
          </button>
        )
      ) : (
        <>
          <button>Other</button>
          <span />
        </>
      )}
    </div>
  );
}

function Value(props: { value: number }) {
  return props.value;
}

export function main() {
  const element = (value = <Value value={12 / 3 / /x/.source.length} />) => value;
  const generic = <T,>(value: T) => value;
  print(element(), generic(5));
}
